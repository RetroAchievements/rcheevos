#if !defined(_WIN32)
#define _DEFAULT_SOURCE /* this must be defined before ANY system headers to get PATH_MAX defined */
#endif

#include "rc_hash_internal.h"

#ifndef RC_HASH_NO_ZIP

#include "../util/rc_compat.h"

#include <limits.h>

struct rc_hash_zip_idx
{
  size_t length;
  uint8_t* data;
};

static int rc_hash_zip_idx_sort(const void* a, const void* b)
{
  const struct rc_hash_zip_idx* A = (struct rc_hash_zip_idx*)a;
  const struct rc_hash_zip_idx* B = (struct rc_hash_zip_idx*)b;
  /* length includes the null terminator, so a shorter string will sort before a longer one */
  size_t len = (A->length < B->length ? A->length : B->length);
  return memcmp(A->data, B->data, len);
}

static void rc_hash_normalize_filename(char* output, const char* filename, size_t filename_len)
{
  const char* ptr = filename;
  const char* stop = filename + filename_len;
  while (ptr < stop) {
    const char c = *ptr++;
    if (c >= 'A' && c <= 'Z') {
      /* all letters should be lowercase */
      *output = c | 0x20;
    }
    else if (c == '\\') {
      /* all path separators should be forward slashes */
      *output = '/';
    }
    else {
      *output = c;
    }

    ++output;
  }
}

typedef int (RC_CCONV* rc_hash_zip_filter_t)(const char* filename, uint32_t filename_len, uint64_t decomp_size, uint32_t crc32, void* userdata);

/* Macros used for writing to a buffer for hashing (undefined again at the end of the file) */
#define RC_ZIP_WRITE_LE32(p,v) { ((uint8_t*)(p))[0] = (uint8_t)((uint32_t)(v) & 0xFF); ((uint8_t*)(p))[1] = (uint8_t)(((uint32_t)(v) >> 8) & 0xFF); ((uint8_t*)(p))[2] = (uint8_t)(((uint32_t)(v) >> 16) & 0xFF); ((uint8_t*)(p))[3] = (uint8_t)((uint32_t)(v) >> 24); }
#define RC_ZIP_WRITE_LE64(p,v) { ((uint8_t*)(p))[0] = (uint8_t)((uint64_t)(v) & 0xFF); ((uint8_t*)(p))[1] = (uint8_t)(((uint64_t)(v) >> 8) & 0xFF); ((uint8_t*)(p))[2] = (uint8_t)(((uint64_t)(v) >> 16) & 0xFF); ((uint8_t*)(p))[3] = (uint8_t)(((uint64_t)(v) >> 24) & 0xFF); ((uint8_t*)(p))[4] = (uint8_t)(((uint64_t)(v) >> 32) & 0xFF); ((uint8_t*)(p))[5] = (uint8_t)(((uint64_t)(v) >> 40) & 0xFF); ((uint8_t*)(p))[6] = (uint8_t)(((uint64_t)(v) >> 48) & 0xFF); ((uint8_t*)(p))[7] = (uint8_t)((uint64_t)(v) >> 56); }

static int rc_hash_zip_file(md5_state_t* md5, void* file_handle,
                            const rc_hash_iterator_t* iterator,
                            rc_hash_zip_filter_t filter_func, void* filter_userdata)
{
  uint8_t buf[2048], *alloc_buf, *cdir_start, *cdir_max, *cdir, *hashdata, eocdirhdr_size, cdirhdr_size, nparents;
  uint32_t cdir_entry_len;
  size_t sizeof_idx, indices_offset, alloc_size;
  int64_t i_file, archive_size, ecdh_ofs, total_files, cdir_size, cdir_ofs;
  struct rc_hash_zip_idx* hashindices, *hashindex;

  rc_file_seek(iterator, file_handle, 0, SEEK_END);
  archive_size = rc_file_tell(iterator, file_handle);

  /* Basic sanity checks - reject files which are too small */
  eocdirhdr_size = 22; /* the 'end of central directory header' is 22 bytes */
  if (archive_size < eocdirhdr_size)
    return rc_hash_iterator_error(iterator, "ZIP is too small");

  /* Macros used for reading ZIP (undefined again at the end of the function) */
  #define RC_ZIP_READ_LE16(p) ((uint16_t)(((const uint8_t*)(p))[0]) | ((uint16_t)(((const uint8_t*)(p))[1]) << 8U))
  #define RC_ZIP_READ_LE32(p) ((uint32_t)(((const uint8_t*)(p))[0]) | ((uint32_t)(((const uint8_t*)(p))[1]) << 8U) | ((uint32_t)(((const uint8_t*)(p))[2]) << 16U) | ((uint32_t)(((const uint8_t*)(p))[3]) << 24U))
  #define RC_ZIP_READ_LE64(p) ((uint64_t)(((const uint8_t*)(p))[0]) | ((uint64_t)(((const uint8_t*)(p))[1]) << 8U) | ((uint64_t)(((const uint8_t*)(p))[2]) << 16U) | ((uint64_t)(((const uint8_t*)(p))[3]) << 24U) | ((uint64_t)(((const uint8_t*)(p))[4]) << 32U) | ((uint64_t)(((const uint8_t*)(p))[5]) << 40U) | ((uint64_t)(((const uint8_t*)(p))[6]) << 48U) | ((uint64_t)(((const uint8_t*)(p))[7]) << 56U))

  /* Find the end of central directory record by scanning the file from the end towards the beginning */
  for (ecdh_ofs = archive_size - sizeof(buf); ; ecdh_ofs -= (sizeof(buf) - 3)) {
    int i, n = sizeof(buf);
    if (ecdh_ofs < 0)
      ecdh_ofs = 0;
    if (n > archive_size)
      n = (int)archive_size;

    rc_file_seek(iterator, file_handle, ecdh_ofs, SEEK_SET);
    if (rc_file_read(iterator, file_handle, buf, n) != (size_t)n)
      return rc_hash_iterator_error(iterator, "ZIP read error");

    for (i = n - 4; i >= 0; --i) {
      if (buf[i] == 'P' && RC_ZIP_READ_LE32(buf + i) == 0x06054b50) /* end of central directory header signature */
        break;
    }

    if (i >= 0) {
      ecdh_ofs += i;
      break;
    }

    if (!ecdh_ofs || (archive_size - ecdh_ofs) >= (0xFFFF + eocdirhdr_size))
      return rc_hash_iterator_error(iterator, "Failed to find ZIP central directory");
  }

  /* Read and verify the end of central directory record. */
  rc_file_seek(iterator, file_handle, ecdh_ofs, SEEK_SET);
  if (rc_file_read(iterator, file_handle, buf, eocdirhdr_size) != eocdirhdr_size)
    return rc_hash_iterator_error(iterator, "Failed to read ZIP central directory");

  /* Read central dir information from end of central directory header */
  total_files = RC_ZIP_READ_LE16(buf + 0x0A);
  cdir_size = RC_ZIP_READ_LE32(buf + 0x0C);
  cdir_ofs = RC_ZIP_READ_LE32(buf + 0x10);

  /* Check if this is a Zip64 file. In the block of code below:
   * - 20 is the size of the ZIP64 end of central directory locator
   * - 56 is the size of the ZIP64 end of central directory header
   */
  if ((cdir_ofs == 0xFFFFFFFF || cdir_size == 0xFFFFFFFF || total_files == 0xFFFF) && ecdh_ofs >= (20 + 56)) {
    /* Read the ZIP64 end of central directory locator if it actually exists */
    rc_file_seek(iterator, file_handle, ecdh_ofs - 20, SEEK_SET);
    if (rc_file_read(iterator, file_handle, buf, 20) == 20 && RC_ZIP_READ_LE32(buf) == 0x07064b50) { /* locator signature */
      /* Found the locator, now read the actual ZIP64 end of central directory header */
      int64_t ecdh64_ofs = (int64_t)RC_ZIP_READ_LE64(buf + 0x08);
      if (ecdh64_ofs <= (archive_size - 56)) {
        rc_file_seek(iterator, file_handle, ecdh64_ofs, SEEK_SET);
        if (rc_file_read(iterator, file_handle, buf, 56) == 56 && RC_ZIP_READ_LE32(buf) == 0x06064b50) { /* header signature */
          total_files = RC_ZIP_READ_LE64(buf + 0x20);
          cdir_size = RC_ZIP_READ_LE64(buf + 0x28);
          cdir_ofs = RC_ZIP_READ_LE64(buf + 0x30);
        }
      }
    }
  }

  /* Basic verificaton of central directory (limit to a 256MB content directory) */
  cdirhdr_size = 46; /* the 'central directory header' is 46 bytes */
  if ((cdir_size >= 0x10000000) || (cdir_size < total_files * cdirhdr_size) || ((cdir_ofs + cdir_size) > archive_size))
    return rc_hash_iterator_error(iterator, "Central directory of ZIP file is invalid");

  /* Allocate once for both directory and our temporary sort index (memory aligned to sizeof(rc_hash_zip_idx)) */
  sizeof_idx = sizeof(struct rc_hash_zip_idx);
  indices_offset = (size_t)((cdir_size + sizeof_idx - 1) / sizeof_idx * sizeof_idx);
  alloc_size = (size_t)(indices_offset + total_files * sizeof_idx);
  alloc_buf = (uint8_t*)malloc(alloc_size);

  /* Read entire central directory to a buffer */
  if (!alloc_buf)
    return rc_hash_iterator_error(iterator, "Could not allocate temporary buffer");

  rc_file_seek(iterator, file_handle, cdir_ofs, SEEK_SET);
  if ((int64_t)rc_file_read(iterator, file_handle, alloc_buf, (int)cdir_size) != cdir_size) {
    free(alloc_buf);
    return rc_hash_iterator_error(iterator, "Failed to read central directory of ZIP file");
  }

  cdir_start = alloc_buf;
  cdir_max = cdir_start + cdir_size - cdirhdr_size;

  /* Write our temporary hash data to the same buffer we read the central directory from.
   * We can do that because the amount of data we keep for each file is guaranteed to be less than the file record.
   */
  hashdata = alloc_buf;
  hashindices = (struct rc_hash_zip_idx*)(alloc_buf + indices_offset);
  hashindex = hashindices;

  /* Now process the central directory file records */
  for (i_file = nparents = 0, cdir = cdir_start; i_file < total_files && cdir >= cdir_start && cdir <= cdir_max; i_file++, cdir += cdir_entry_len) {
    const uint8_t* name;
    uint32_t signature = RC_ZIP_READ_LE32(cdir + 0x00);
    uint32_t method = RC_ZIP_READ_LE16(cdir + 0x0A);
    uint32_t crc32 = RC_ZIP_READ_LE32(cdir + 0x10);
    uint64_t comp_size = RC_ZIP_READ_LE32(cdir + 0x14);
    uint64_t decomp_size = RC_ZIP_READ_LE32(cdir + 0x18);
    uint32_t filename_len = RC_ZIP_READ_LE16(cdir + 0x1C);
    int32_t  extra_len = RC_ZIP_READ_LE16(cdir + 0x1E);
    int32_t  comment_len = RC_ZIP_READ_LE16(cdir + 0x20);
    int32_t  external_attr = RC_ZIP_READ_LE16(cdir + 0x26);
    uint64_t local_hdr_ofs = RC_ZIP_READ_LE32(cdir + 0x2A);
    cdir_entry_len = cdirhdr_size + filename_len + extra_len + comment_len;

    if (signature != 0x02014b50) /* expected central directory entry signature */
      break;

    /* Ignore records describing a directory (we only hash file records) */
    name = (cdir + cdirhdr_size);
    if (filename_len == 0 || name[filename_len - 1] == '/' || name[filename_len - 1] == '\\' || (external_attr & 0x10))
      continue;

    /* Handle Zip64 fields */
    if (decomp_size == 0xFFFFFFFF || comp_size == 0xFFFFFFFF || local_hdr_ofs == 0xFFFFFFFF) {
      int invalid = 0;
      const uint8_t* x = cdir + cdirhdr_size + filename_len, * xEnd, * field, * fieldEnd;
      for (xEnd = x + extra_len; (x + (sizeof(uint16_t) * 2)) < xEnd; x = fieldEnd) {
        field = x + (sizeof(uint16_t) * 2);
        fieldEnd = field + RC_ZIP_READ_LE16(x + 2);
        if (RC_ZIP_READ_LE16(x) != 0x0001 || fieldEnd > xEnd)
          continue; /* Not the Zip64 extended information extra field */

        if (decomp_size == 0xFFFFFFFF) {
          if ((unsigned)(fieldEnd - field) < sizeof(uint64_t)) {
            invalid = 1;
            break;
          }

          decomp_size = RC_ZIP_READ_LE64(field);
          field += sizeof(uint64_t);
        }

        if (comp_size == 0xFFFFFFFF) {
          if ((unsigned)(fieldEnd - field) < sizeof(uint64_t)) {
            invalid = 1;
            break;
          }

          comp_size = RC_ZIP_READ_LE64(field);
          field += sizeof(uint64_t);
        }

        if (local_hdr_ofs == 0xFFFFFFFF) {
          if ((unsigned)(fieldEnd - field) < sizeof(uint64_t)) {
            invalid = 1;
            break;
          }

          local_hdr_ofs = RC_ZIP_READ_LE64(field);
          field += sizeof(uint64_t);
        }

        break;
      }

      if (invalid) {
        free(alloc_buf);
        return rc_hash_iterator_error(iterator, "Encountered invalid Zip64 file");
      }
    }

    /* Basic sanity check on file record */
    /* 30 is the length of the local directory header preceeding the compressed data */
    if ((!method && decomp_size != comp_size) || (decomp_size && !comp_size) ||
        ((local_hdr_ofs + 30 + comp_size) > (uint64_t)archive_size)) {
      free(alloc_buf);
      return rc_hash_iterator_error(iterator, "Encountered invalid entry in ZIP central directory");
    }

    if (filter_func) {
      int filtered = filter_func((const char*)name, filename_len, decomp_size, crc32, filter_userdata);
      if (filtered < 0) {
        free(alloc_buf);
        return 0;
      }

      if (filtered) /* this file shouldn't be hashed */
        continue;
    }

    /* Write the pointer and length of the data we record about this file */
    hashindex->data = hashdata;
    hashindex->length = filename_len + 1 + 4 + 8;
    hashindex++;

    rc_hash_iterator_verbose_formatted(iterator, "File in ZIP: %.*s (%u bytes, CRC32 = %08X)", filename_len, (const char*)name, (unsigned)decomp_size, crc32);

    /* Store a normalized copy of the file name in the hash data buffer */
    rc_hash_normalize_filename((char*)hashdata, (const char*)name, filename_len);
    hashdata += filename_len;

    /* Add zero terminator, CRC32 and decompressed size to the hash data buffer */
    *(hashdata++) = '\0';
    RC_ZIP_WRITE_LE32(hashdata, crc32);
    hashdata += 4;
    RC_ZIP_WRITE_LE64(hashdata, decomp_size);
    hashdata += 8;
  }

  rc_hash_iterator_verbose_formatted(iterator, "Hashing %u files in ZIP archive", (unsigned)(hashindex - hashindices));

  /* Sort the file list indices */
  qsort(hashindices, (hashindex - hashindices), sizeof(struct rc_hash_zip_idx), rc_hash_zip_idx_sort);

  /* Hash the data in the order of the now sorted indices */
  for (; hashindices != hashindex; hashindices++)
    md5_append(md5, hashindices->data, (int)hashindices->length);

  free(alloc_buf);

  return 1;

  #undef RC_ZIP_READ_LE16
  #undef RC_ZIP_READ_LE32
  #undef RC_ZIP_READ_LE64
}

/* ===================================================== */

typedef struct rc_hash_extracted_file
{
  char filename[64];
  uint64_t size;
  uint32_t crc32;
  uint8_t is_module;
} rc_hash_extracted_file_t;

static int rc_hash_extracted_file_sort(const void* a, const void* b)
{
  const struct rc_hash_extracted_file* A = (struct rc_hash_extracted_file*)a;
  const struct rc_hash_extracted_file* B = (struct rc_hash_extracted_file*)b;
  return strcmp(A->filename, B->filename);
}

static uint32_t rc_hash_crc32(uint32_t crc, const uint8_t* data, size_t size)
{
  /* CRC-32 as used by zip files (reflected polynomial 0xEDB88320), one nibble at a time */
  static const uint32_t table[16] = {
    0x00000000, 0x1DB71064, 0x3B6E20C8, 0x26D930AC, 0x76DC4190, 0x6B6B51F4, 0x4DB26158, 0x5005713C,
    0xEDB88320, 0xF00F9344, 0xD6D6A3E8, 0xCB61B38C, 0x9B64C2B0, 0x86D3D2D4, 0xA00AE278, 0xBDBDF21C
  };

  crc = ~crc;
  while (size--) {
    crc ^= *data++;
    crc = (crc >> 4) ^ table[crc & 0x0F];
    crc = (crc >> 4) ^ table[crc & 0x0F];
  }

  return ~crc;
}

static int rc_hash_read_extracted_file(const rc_hash_iterator_t* iterator, const char* path, rc_hash_extracted_file_t* file)
{
  const size_t buffer_size = 65536;
  uint8_t* buffer;
  size_t count;

  void* file_handle = rc_file_open(iterator, path);
  if (!file_handle)
    return rc_hash_iterator_error_formatted(iterator, "Could not open %s", rc_path_get_filename(path));

  buffer = (uint8_t*)malloc(buffer_size);
  if (!buffer) {
    rc_file_close(iterator, file_handle);
    return rc_hash_iterator_error(iterator, "Could not allocate temporary buffer");
  }

  /* the whole file goes into the CRC32, which has to match the one in the zip directory */
  file->crc32 = 0;
  file->size = 0;
  while ((count = rc_file_read(iterator, file_handle, buffer, (int)buffer_size)) > 0) {
    file->crc32 = rc_hash_crc32(file->crc32, buffer, count);
    file->size += count;
  }

  free(buffer);
  rc_file_close(iterator, file_handle);

  rc_hash_iterator_verbose_formatted(iterator, "Read %s (%u bytes, CRC32 = %08X)", file->filename, (unsigned)file->size, file->crc32);
  return 1;
}

static void rc_hash_append_extracted_file(md5_state_t* md5, const rc_hash_extracted_file_t* file)
{
  uint8_t record[12];

  /* the file name with its zero terminator, then CRC32 and size, as rc_hash_zip_file records them */
  md5_append(md5, (const md5_byte_t*)file->filename, (int)strlen(file->filename) + 1);

  RC_ZIP_WRITE_LE32(&record[0], file->crc32);
  RC_ZIP_WRITE_LE64(&record[4], file->size);
  md5_append(md5, record, sizeof(record));
}

static int rc_hash_get_extracted_files(const rc_hash_iterator_t* iterator, rc_hash_extracted_file_t** files_out)
{
  void* dir_handle = rc_dir_open(iterator, iterator->path);
  rc_hash_extracted_file_t* files;
  int capacity = 16;
  int index = 0;

  if (!dir_handle)
    return 0;

  files = (rc_hash_extracted_file_t*)malloc(capacity * sizeof(rc_hash_extracted_file_t));
  if (files) {
    while (rc_dir_next(iterator, dir_handle, files[index].filename, sizeof(files[index].filename))) {
      /* NOTE: this logic assumes that there are no subdirectories. If subdirectories exist, they
       *       will be ignored. ZIP files do support subdirectories, so there could be a discrepancy 
       *       in the resulting hash. If subdirectory support is required, filename may have to be
       *       allocated, which may be necessary anyway if a filename longer than 63 characters is found. */
      if (rc_dir_is_entry_dir(iterator, dir_handle))
        continue;

      index++;
      if (index == capacity) {
        rc_hash_extracted_file_t* new_files;

        char buffer[64];
        if (!rc_dir_next(iterator, dir_handle, buffer, sizeof(buffer)))
          break;

        capacity += 16;
        new_files = (rc_hash_extracted_file_t*)realloc(files, capacity * sizeof(rc_hash_extracted_file_t));
        if (!new_files) {
          free(files);
          files = NULL;
          index = 0;
          break;
        }

        files = new_files;
        memcpy(files[index].filename, buffer, sizeof(files[index].filename));
        index++;
      }
    }
  }

  rc_dir_close(iterator, dir_handle);
  *files_out = files;
  return index;
}

/* ===================================================== */

#ifndef PATH_MAX
 #ifdef MAX_PATH
  #define PATH_MAX MAX_PATH /* Windows */
 #else
  #define PATH_MAX 4096 /* recommended fallback if not defined */
 #endif
#endif

static int rc_hash_arcade_extracted(char hash[33], const rc_hash_iterator_t* iterator)
{
  struct rc_hash_extracted_file* files = NULL;
  int num_files = rc_hash_get_extracted_files(iterator, &files);
  char path[PATH_MAX];
  md5_state_t md5;
  int result = 1;
  int i;

  for (i = 0; i < num_files; i++) {
    snprintf(path, sizeof(path), "%s/%s", iterator->path, files[i].filename);
    if (!rc_hash_read_extracted_file(iterator, path, &files[i])) {
      result = 0;
      break;
    }

    rc_hash_normalize_filename(files[i].filename, files[i].filename, strlen(files[i].filename));
  }

  if (result) {
    qsort(files, num_files, sizeof(struct rc_hash_extracted_file), rc_hash_extracted_file_sort);

    md5_init(&md5);
    for (i = 0; i < num_files; i++)
      rc_hash_append_extracted_file(&md5, &files[i]);

    result = rc_hash_finalize(iterator, &md5, hash);
  }

  if (files)
    free(files);

  return result;
}

static int rc_hash_arcade_zip(char hash[33], const rc_hash_iterator_t* iterator)
{
  md5_state_t md5;
  int res;

  void* file_handle = rc_file_open(iterator, iterator->path);
  if (!file_handle)
    return rc_hash_iterator_error(iterator, "Could not open file");

  md5_init(&md5);
  res = rc_hash_zip_file(&md5, file_handle, iterator, NULL, NULL);
  rc_file_close(iterator, file_handle);

  if (!res)
    return 0;

  return rc_hash_finalize(iterator, &md5, hash);
}

int rc_hash_arcade(char hash[33], const rc_hash_iterator_t* iterator)
{
  /* some emulators will receive a path to the extracted romset instead of a compressed romset.
   * for those emulators, `iterator->path` will be a folder, and therefore won't have an extension.
   */
  const char* filename = rc_path_get_filename(iterator->path);
  const char* ext = rc_path_get_extension(filename);
  if (!*ext)
    return rc_hash_arcade_extracted(hash, iterator);

  return rc_hash_arcade_zip(hash, iterator);
}

/* ===================================================== */

static int rc_hash_arduboyfx_filter(const char* filename, uint32_t filename_len, uint64_t decomp_size, uint32_t crc32, void* userdata)
{
  (void)decomp_size;
  (void)crc32;
  (void)userdata;

  /* An .arduboy file is a zip file containing an info.json pointing at one or more bin
   * and hex files. It can also contain a bunch of screenshots, but we don't care about
   * those. As they're also referenced in the info.json, we have to ignore that too.
   * Instead of ignoring the info.json and all image files, only process any bin/hex files */
  if (filename_len > 4) {
    const char* ext = &filename[filename_len - 4];
    if (strncasecmp(ext, ".hex", 4) == 0 || strncasecmp(ext, ".bin", 4) == 0)
      return 0; /* keep hex and bin */
  }

  return 1; /* filter everything else */
}

int rc_hash_arduboyfx(char hash[33], const rc_hash_iterator_t* iterator)
{
  md5_state_t md5;
  int res;

  void* file_handle = rc_file_open(iterator, iterator->path);
  if (!file_handle)
    return rc_hash_iterator_error(iterator, "Could not open file");

  md5_init(&md5);
  res = rc_hash_zip_file(&md5, file_handle, iterator, rc_hash_arduboyfx_filter, NULL);
  rc_file_close(iterator, file_handle);

  if (!res)
    return 0;

  return rc_hash_finalize(iterator, &md5, hash);
}

/* ===================================================== */

/* A Zeebo game is a BREW application: one or more modules (mod/<id>/<name>.mod), each with a
 * manifest (mif/<id>.mif), plus resources. A game is identified by its main module and that
 * module's manifest, hashed as the directory records of a zip holding just those two files.
 * A zipped game and an extracted one have the same hash. */

/* Finds the mod/<id>/<name>.mod or mif/<id>.mif at the end of a path, and copies it into file->path.
 * Returns the offset of the folder in the path, or -1 if the path doesn't follow the layout. */
static int64_t rc_hash_zeebo_parse(rc_hash_extracted_file_t* file, const char* path, size_t path_len, uint8_t is_module)
{
  const char* folder = is_module ? "mod" : "mif";
  const char* ext = is_module ? ".mod" : ".mif";
  int separators = is_module ? 2 : 1;
  size_t start = path_len;

  if (path_len < 4 || strncasecmp(&path[path_len - 4], ext, 4) != 0)
    return -1;

  /* walk back to the separator that follows the folder */
  while (separators) {
    if (start == 0)
      return -1;

    --start;
    if (path[start] == '/' || path[start] == '\\')
      --separators;
  }

  /* the folder must be a whole path component, and the id can't be empty */
  if (start < 3 || strncasecmp(&path[start - 3], folder, 3) != 0)
    return -1;
  if (start > 3 && path[start - 4] != '/' && path[start - 4] != '\\')
    return -1;
  if (path[start + 1] == '/' || path[start + 1] == '\\' || start + 1 == path_len - 4)
    return -1;

  start -= 3;
  if (path_len - start >= sizeof(file->filename))
    return -1;
  path_len -= start;

  /* same conversions as the zip directory records */
  rc_hash_normalize_filename(file->filename, &path[start], path_len);

  /* mod/<id>/<name>.mod or mif/<id>.mif, as a zip directory record holds it */
  file->filename[path_len] = '\0';
  file->is_module = is_module;
  return (int64_t)start;
}

static size_t rc_hash_zeebo_id_len(const rc_hash_extracted_file_t* file)
{
  /* the id follows the folder: mod/<id>/<name>.mod or mif/<id>.mif */
  const char* id = &file->filename[4];
  return file->is_module ? (size_t)(strchr(id, '/') - id) : strlen(id) - 4;
}

static int rc_hash_zeebo_is_manifest_of(const rc_hash_extracted_file_t* manifest, const rc_hash_extracted_file_t* module)
{
  const size_t id_len = rc_hash_zeebo_id_len(module);
  return !manifest->is_module && rc_hash_zeebo_id_len(manifest) == id_len &&
    memcmp(&manifest->filename[4], &module->filename[4], id_len) == 0;
}

static int rc_hash_zeebo_finalize(char hash[33], const rc_hash_iterator_t* iterator,
                                  const rc_hash_extracted_file_t* module, const rc_hash_extracted_file_t* manifest)
{
  md5_state_t md5;

  rc_hash_iterator_verbose_formatted(iterator, "Hashing Zeebo module %s with manifest %s", module->filename, manifest->filename);

  /* mif/ sorts before mod/, which is the order rc_hash_zip_file would hash them in */
  md5_init(&md5);
  rc_hash_append_extracted_file(&md5, manifest);
  rc_hash_append_extracted_file(&md5, module);

  return rc_hash_finalize(iterator, &md5, hash);
}

/* ===================================================== */

struct rc_hash_zeebo_zip_state
{
  const rc_hash_iterator_t* iterator;
  rc_hash_extracted_file_t* files;
  size_t num_files;
  size_t max_files;
};

static int rc_hash_zeebo_zip_filter(const char* filename, uint32_t filename_len, uint64_t decomp_size, uint32_t crc32, void* userdata)
{
  struct rc_hash_zeebo_zip_state* state = (struct rc_hash_zeebo_zip_state*)userdata;
  rc_hash_extracted_file_t* file;

  if (state->num_files == state->max_files) {
    const size_t max_files = state->max_files ? state->max_files * 2 : 8;
    rc_hash_extracted_file_t* files = (rc_hash_extracted_file_t*)realloc(state->files, max_files * sizeof(rc_hash_extracted_file_t));
    if (!files) {
      rc_hash_iterator_error(state->iterator, "Could not allocate temporary buffer");
      return -1;
    }

    state->files = files;
    state->max_files = max_files;
  }

  /* collect the modules and the manifests. the game is chosen once all of them are known */
  file = &state->files[state->num_files];
  if (rc_hash_zeebo_parse(file, filename, filename_len, 1) >= 0 ||
      rc_hash_zeebo_parse(file, filename, filename_len, 0) >= 0) {
    file->crc32 = crc32;
    file->size = decomp_size;
    state->num_files++;
  }

  return 1; /* nothing is hashed from the directory itself */
}

static int rc_hash_zeebo_zip(char hash[33], const rc_hash_iterator_t* iterator)
{
  struct rc_hash_zeebo_zip_state state;
  const rc_hash_extracted_file_t* module = NULL;
  const rc_hash_extracted_file_t* manifest = NULL;
  md5_state_t unused_md5;
  size_t i, j;
  int res;

  void* file_handle = rc_file_open(iterator, iterator->path);
  if (!file_handle)
    return rc_hash_iterator_error(iterator, "Could not open file");

  memset(&state, 0, sizeof(state));
  state.iterator = iterator;

  md5_init(&unused_md5);
  res = rc_hash_zip_file(&unused_md5, file_handle, iterator, rc_hash_zeebo_zip_filter, &state);
  rc_file_close(iterator, file_handle);

  if (res) {
    /* A game may come with extension modules, like a shared engine. Those don't declare an applet,
     * so their manifests lack the applet's name and icons - the main module has the largest one */
    for (i = 0; i < state.num_files; i++) {
      if (!state.files[i].is_module)
        continue;

      for (j = 0; j < state.num_files; j++) {
        if (rc_hash_zeebo_is_manifest_of(&state.files[j], &state.files[i])) {
          if (!module || state.files[j].size > manifest->size ||
              (state.files[j].size == manifest->size && strcmp(state.files[i].filename, module->filename) < 0)) {
            module = &state.files[i];
            manifest = &state.files[j];
          }
          break;
        }
      }
    }

    if (module)
      res = rc_hash_zeebo_finalize(hash, iterator, module, manifest);
    else
      res = rc_hash_iterator_error(iterator, "Could not find a Zeebo module with its manifest");
  }

  free(state.files);
  return res;
}

/* ===================================================== */

static int rc_hash_zeebo_extracted(char hash[33], const rc_hash_iterator_t* iterator)
{
  rc_hash_extracted_file_t module, manifest;
  const char* path = iterator->path;
  const size_t path_len = strlen(path);
  size_t folder, id_len;
  char* manifest_path;
  int64_t offset;
  int res;

  offset = rc_hash_zeebo_parse(&module, path, path_len, 1);
  if (offset < 0)
    return rc_hash_iterator_error(iterator, "Zeebo module is not in a mod/<id>/ folder");

  /* the manifest is in a mif folder next to the mod folder: <root>/mif/<id>.mif */
  folder = (size_t)offset;
  id_len = rc_hash_zeebo_id_len(&module);
  manifest_path = (char*)malloc(folder + 4 + id_len + 5);
  if (!manifest_path)
    return rc_hash_iterator_error(iterator, "Could not allocate temporary buffer");

  memcpy(manifest_path, path, folder);
  memcpy(&manifest_path[folder], "mif", 3);
  manifest_path[folder + 3] = path[folder + 3]; /* same separator as the mod folder */
  memcpy(&manifest_path[folder + 4], &path[folder + 4], id_len);
  memcpy(&manifest_path[folder + 4 + id_len], ".mif", 5);

  rc_hash_zeebo_parse(&manifest, manifest_path, folder + 4 + id_len + 4, 0);

  res = rc_hash_read_extracted_file(iterator, path, &module) &&
        rc_hash_read_extracted_file(iterator, manifest_path, &manifest) &&
        rc_hash_zeebo_finalize(hash, iterator, &module, &manifest);

  free(manifest_path);
  return res;
}

int rc_hash_zeebo(char hash[33], const rc_hash_iterator_t* iterator)
{
  if (rc_path_compare_extension(iterator->path, "zip"))
    return rc_hash_zeebo_zip(hash, iterator);

  return rc_hash_zeebo_extracted(hash, iterator);
}

/* ===================================================== */

struct rc_hash_ms_dos_dosz_state {
  const char* path;
  const struct rc_hash_ms_dos_dosz_state* child;

  md5_state_t* md5;
  const rc_hash_iterator_t* iterator;
  void* file_handle;
  uint32_t nparents;
};

static int rc_hash_dosz(struct rc_hash_ms_dos_dosz_state* dosz);

static int rc_hash_ms_dos_parent(const struct rc_hash_ms_dos_dosz_state* child,
                                 const char* parentname, uint32_t parentname_len)
{
  const char* lastfslash = strrchr(child->path, '/');
  const char* lastbslash = strrchr(child->path, '\\');
  const char* lastslash = (lastbslash > lastfslash ? lastbslash : lastfslash);
  size_t dir_len = (lastslash ? (lastslash + 1 - child->path) : 0);
  char* parent_path = (char*)malloc(dir_len + parentname_len + 1);
  struct rc_hash_ms_dos_dosz_state parent;
  const struct rc_hash_ms_dos_dosz_state* check;
  void* parent_handle;
  int parent_res;

  /* Build the path of the parent by combining the directory of the current file with the name */
  if (!parent_path)
    return rc_hash_iterator_error(child->iterator, "Could not allocate temporary buffer");

  memcpy(parent_path, child->path, dir_len);
  memcpy(parent_path + dir_len, parentname, parentname_len);
  parent_path[dir_len + parentname_len] = '\0';

  /* Make sure there is no recursion where a parent DOSZ is an already seen child DOSZ */
  for (check = child->child; check; check = check->child) {
    if (!strcmp(check->path, parent_path)) {
      free(parent_path);
      return rc_hash_iterator_error(child->iterator, "Invalid DOSZ file with recursive parents");
    }
  }

  /* Try to open the parent DOSZ file */
  parent_handle = rc_file_open(child->iterator, parent_path);
  if (!parent_handle) {
    rc_hash_iterator_error_formatted(child->iterator, "DOSZ parent file '%s' does not exist", parent_path);
    free(parent_path);
    return 0;
  }

  /* Fully hash the parent DOSZ ahead of the child */
  memcpy(&parent, child, sizeof(parent));
  parent.path = parent_path;
  parent.child = child;
  parent.file_handle = parent_handle;
  parent_res = rc_hash_dosz(&parent);
  rc_file_close(child->iterator, parent_handle);
  free(parent_path);
  return parent_res;
}

static int rc_hash_ms_dos_dosc(const struct rc_hash_ms_dos_dosz_state* dosz)
{
  size_t path_len = strlen(dosz->path);
  if (dosz->path[path_len - 1] == 'z' || dosz->path[path_len - 1] == 'Z') {
    void* file_handle;
    char* dosc_path = strdup(dosz->path);
    if (!dosc_path)
      return rc_hash_iterator_error(dosz->iterator, "Could not allocate temporary buffer");

    /* Swap the z to c and use the same capitalization, hash the file if it exists */
    dosc_path[path_len - 1] = (dosz->path[path_len - 1] == 'z' ? 'c' : 'C');
    file_handle = rc_file_open(dosz->iterator, dosc_path);
    free(dosc_path);

    if (file_handle) {
      /* Hash the entire contents of the DOSC file */
      int res = rc_hash_zip_file(dosz->md5, file_handle, dosz->iterator, NULL, NULL);
      rc_file_close(dosz->iterator, file_handle);
      if (!res)
        return 0;
    }
  }

  return 1;
}

static int rc_hash_dosz_filter(const char* filename, uint32_t filename_len, uint64_t decomp_size, uint32_t crc32, void* userdata)
{
  struct rc_hash_ms_dos_dosz_state* dosz = (struct rc_hash_ms_dos_dosz_state*)userdata;
  (void)crc32;

  /* A DOSZ file can contain a special empty <base>.dosz.parent file in its root which means a parent dosz file is used */
  if (decomp_size == 0 && filename_len > 7 &&
    strncasecmp(&filename[filename_len - 7], ".parent", 7) == 0 &&
    !memchr(filename, '/', filename_len) &&
    !memchr(filename, '\\', filename_len))
  {
    /* A DOSZ file can only have one parent file */
    if (dosz->nparents++)
      return -1;

    /* process the parent. if it fails, stop */
    if (!rc_hash_ms_dos_parent(dosz, filename, (filename_len - 7)))
      return -1;

    /* We don't hash this meta file so a user is free to rename it and the parent file */
    return 1;
  }

  return 0;
}

static int rc_hash_dosz(struct rc_hash_ms_dos_dosz_state* dosz)
{
  if (!rc_hash_zip_file(dosz->md5, dosz->file_handle, dosz->iterator, rc_hash_dosz_filter, dosz))
    return 0;

  /* A DOSZ file can only have one parent file */
  if (dosz->nparents > 1)
    return rc_hash_iterator_error(dosz->iterator, "Invalid DOSZ file with multiple parents");

  /* Check if an associated .dosc file exists */
  if (!rc_hash_ms_dos_dosc(dosz))
    return 0;

  return 1;
}

int rc_hash_ms_dos(char hash[33], const rc_hash_iterator_t* iterator)
{
  struct rc_hash_ms_dos_dosz_state dosz;
  md5_state_t md5;
  int res;

  void* file_handle = rc_file_open(iterator, iterator->path);
  if (!file_handle)
    return rc_hash_iterator_error(iterator, "Could not open file");

  memset(&dosz, 0, sizeof(dosz));
  dosz.path = iterator->path;
  dosz.file_handle = file_handle;
  dosz.iterator = iterator;
  dosz.md5 = &md5;

  md5_init(&md5);
  res = rc_hash_dosz(&dosz);
  rc_file_close(iterator, file_handle);

  if (!res)
    return 0;

  return rc_hash_finalize(iterator, &md5, hash);
}

#undef RC_ZIP_WRITE_LE32
#undef RC_ZIP_WRITE_LE64

#endif /* RC_HASH_NO_ZIP */
