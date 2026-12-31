#if !defined(_WIN32)
 #define _DEFAULT_SOURCE /* this must be defined before ANY system headers to get DT_DIR defined */
#endif

#include "rc_hash.h"

#include "rc_hash_internal.h"

#include "../util/rc_compat.h"

#if defined(_WIN32)
 #define WIN32_LEAN_AND_MEAN
 #include <windows.h>
 #include <share.h>
#else
 #include <dirent.h>
 #include <sys/stat.h>
#endif

#include <ctype.h>
#include <stdarg.h>

const char* rc_path_get_filename(const char* path);
static int rc_hash_from_file(char hash[33], int algorithm_id, const rc_hash_iterator_t* iterator);

/* ===================================================== */

static rc_hash_message_callback_deprecated g_error_message_callback = NULL;
static rc_hash_message_callback_deprecated g_verbose_message_callback = NULL;

static void rc_hash_call_g_error_message_callback(const char* message, const rc_hash_iterator_t* iterator)
{
  (void)iterator;
  g_error_message_callback(message);
}

static void rc_hash_call_g_verbose_message_callback(const char* message, const rc_hash_iterator_t* iterator)
{
  (void)iterator;
  g_verbose_message_callback(message);
}

static void rc_hash_dispatch_message_va(const rc_hash_message_callback_func callback,
  const rc_hash_iterator_t* iterator, const char* format, va_list args)
{
  char buffer[1024];

#ifdef __STDC_SECURE_LIB__
  vsprintf_s(buffer, sizeof(buffer), format, args);
#elif __STDC_VERSION__ >= 199901L /* vsnprintf requires c99 */
  vsnprintf(buffer, sizeof(buffer), format, args);
#else /* c89 doesn't have a size-limited vsprintf function - assume the buffer is large enough */
  vsprintf(buffer, format, args);
#endif

  callback(buffer, iterator);
}

void rc_hash_init_error_message_callback(rc_hash_message_callback_deprecated callback)
{
  g_error_message_callback = callback;
}

static rc_hash_message_callback_func rc_hash_get_error_message_callback(const rc_hash_callbacks_t* callbacks)
{
  if (callbacks && callbacks->error_message)
    return callbacks->error_message;

  if (g_error_message_callback)
    return rc_hash_call_g_error_message_callback;

  if (callbacks && callbacks->verbose_message)
    return callbacks->verbose_message;

  if (g_verbose_message_callback)
    return rc_hash_call_g_verbose_message_callback;

  return NULL;
}

int rc_hash_iterator_error(const rc_hash_iterator_t* iterator, const char* message)
{
  rc_hash_message_callback_func message_callback = rc_hash_get_error_message_callback(&iterator->callbacks);

  if (message_callback)
    message_callback(message, iterator);

  return 0;
}

int rc_hash_iterator_error_formatted(const rc_hash_iterator_t* iterator, const char* format, ...)
{
  rc_hash_message_callback_func message_callback = rc_hash_get_error_message_callback(&iterator->callbacks);

  if (message_callback) {
    va_list args;
    va_start(args, format);
    rc_hash_dispatch_message_va(message_callback, iterator, format, args);
    va_end(args);
  }

  return 0;
}

void rc_hash_init_verbose_message_callback(rc_hash_message_callback_deprecated callback)
{
  g_verbose_message_callback = callback;
}

void rc_hash_iterator_verbose(const rc_hash_iterator_t* iterator, const char* message)
{
  if (iterator->callbacks.verbose_message)
    iterator->callbacks.verbose_message(message, iterator);
  else if (g_verbose_message_callback)
    g_verbose_message_callback(message);
}

void rc_hash_iterator_verbose_formatted(const rc_hash_iterator_t* iterator, const char* format, ...)
{
  if (iterator->callbacks.verbose_message) {
    va_list args;
    va_start(args, format);
    rc_hash_dispatch_message_va(iterator->callbacks.verbose_message, iterator, format, args);
    va_end(args);
  }
  else if (g_verbose_message_callback) {
    va_list args;
    va_start(args, format);
    rc_hash_dispatch_message_va(rc_hash_call_g_verbose_message_callback, iterator, format, args);
    va_end(args);
  }
}

/* ===================================================== */

static struct rc_hash_filereader g_filereader_funcs;
static struct rc_hash_filereader* g_filereader = NULL;

#if defined(WINVER) && WINVER >= 0x0500
static void* filereader_open(const char* path)
{
  /* Windows requires using wchar APIs for Unicode paths */
  /* Note that MultiByteToWideChar will only be defined for >= Windows 2000 */
  wchar_t* wpath;
  int wpath_length;
  FILE* fp;

  /* Calculate wpath length from path */
  wpath_length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, NULL, 0);
  if (wpath_length == 0) /* 0 indicates error (this is likely from invalid UTF-8) */
    return NULL;

  wpath = (wchar_t*)malloc(wpath_length * sizeof(wchar_t));
  if (!wpath)
    return NULL;

  if (MultiByteToWideChar(CP_UTF8, 0, path, -1, wpath, wpath_length) == 0) {
    free(wpath);
    return NULL;
  }

 #if defined(__STDC_SECURE_LIB__)
  /* have to use _SH_DENYNO because some cores lock the file while its loaded */
  fp = _wfsopen(wpath, L"rb", _SH_DENYNO);
 #else
  fp = _wfopen(wpath, L"rb");
 #endif

  free(wpath);
  return fp;
}
#else /* !WINVER >= 0x0500 */
static void* filereader_open(const char* path)
{
 #if defined(__STDC_SECURE_LIB__)
  #if defined(WINVER)
   /* have to use _SH_DENYNO because some cores lock the file while its loaded */
   return _fsopen(path, "rb", _SH_DENYNO);
  #else /* !WINVER */
   FILE *fp;
   fopen_s(&fp, path, "rb");
   return fp;
  #endif
 #else /* !__STDC_SECURE_LIB__ */
  return fopen(path, "rb");
 #endif
}
#endif /* WINVER >= 0x0500 */

static void filereader_seek(void* file_handle, int64_t offset, int origin)
{
#if defined(_WIN32)
  _fseeki64((FILE*)file_handle, offset, origin);
#elif defined(_LARGEFILE64_SOURCE)
  fseeko64((FILE*)file_handle, offset, origin);
#else
  fseek((FILE*)file_handle, offset, origin);
#endif
}

static int64_t filereader_tell(void* file_handle)
{
#if defined(_WIN32)
  return _ftelli64((FILE*)file_handle);
#elif defined(_LARGEFILE64_SOURCE)
  return ftello64((FILE*)file_handle);
#else
  return ftell((FILE*)file_handle);
#endif
}

static size_t filereader_read(void* file_handle, void* buffer, size_t requested_bytes)
{
  return fread(buffer, 1, requested_bytes, (FILE*)file_handle);
}

static void filereader_close(void* file_handle)
{
  fclose((FILE*)file_handle);
}

typedef struct rc_dir_iterator {
#if defined(_WIN32)
  WIN32_FIND_DATA entry;
  HANDLE handle;
  int first;
#else
  char* base_dir;
  size_t base_dir_len;
  DIR* dir;
  struct dirent* entry;
#endif
} rc_dir_iterator_t;

static void* filereader_dir_open(const char* path_utf8)
{
#if defined(_WIN32)
  char path[MAX_PATH];
#endif

  rc_dir_iterator_t* dir_handle = (rc_dir_iterator_t*)calloc(1, sizeof(rc_dir_iterator_t));
  if (!dir_handle)
    return NULL;

#if defined(_WIN32)
  snprintf(path, sizeof(path), "%s\\*", path_utf8);

  if ((dir_handle->handle = FindFirstFileA(path, &dir_handle->entry)) == INVALID_HANDLE_VALUE) {
     free(dir_handle);
     return NULL;
  }

  dir_handle->first = 1;
#else
  dir_handle->dir = opendir(path_utf8);
  if (!dir_handle->dir) {
    free(dir_handle);
    return NULL;
  }

  dir_handle->base_dir = strdup(path_utf8);
  dir_handle->base_dir_len = strlen(path_utf8);
#endif

  return dir_handle;
}

static int filereader_dir_next(void* dir_handle, char path_utf8[], size_t path_utf8_size)
{
  rc_dir_iterator_t* dir = (rc_dir_iterator_t*)dir_handle;
#if defined(_WIN32)
  if (dir->first)
    dir->first = 0;
  else if (!FindNextFileA(dir->handle, &dir->entry))
    return 0;

  snprintf(path_utf8, path_utf8_size, "%s", dir->entry.cFileName);
  return 1;
#else
  if ((dir->entry = readdir(dir->dir)) == NULL)
    return 0;

  if (strcmp(dir->entry->d_name, ".") == 0 || strcmp(dir->entry->d_name, "..") == 0)
    return filereader_dir_next(dir_handle, path_utf8, path_utf8_size);

  snprintf(path_utf8, path_utf8_size, "%s", dir->entry->d_name);
  return 1;
#endif
}

static int filereader_is_entry_dir(void* dir_handle)
{
  const rc_dir_iterator_t* dir = (const rc_dir_iterator_t*)dir_handle;
#if defined(_WIN32)
  return dir->entry.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY;
#else
  size_t path_size;
  char* path;
  struct stat st;
  int result;

#if defined(_DIRENT_HAVE_D_TYPE)
  if (dir->entry->d_type != DT_UNKNOWN)
    return (dir->entry->d_type == DT_DIR);
#endif

  path_size = dir->base_dir_len + 1 + strlen(dir->entry->d_name) + 1;
  path = malloc(path_size);
  if (!path)
    return 0;

  snprintf(path, path_size, "%s/%s", dir->base_dir, dir->entry->d_name);
  result = stat(path, &st) == 0 && S_ISDIR(st.st_mode);

  free(path);

  return result;
#endif
}

static void filereader_dir_close(void* dir_handle)
{
  rc_dir_iterator_t* dir = (rc_dir_iterator_t*)dir_handle;
#if defined(_WIN32)
  if (dir->handle != INVALID_HANDLE_VALUE)
    FindClose(dir->handle);
#else
  if (dir->dir != NULL)
    closedir(dir->dir);
  if (dir->base_dir != NULL)
    free(dir->base_dir);
#endif

  free(dir);
}

/* for unit tests - normally would call rc_hash_init_custom_filereader(NULL) */
void rc_hash_reset_filereader(void)
{
  g_filereader = NULL;
}

void rc_hash_init_custom_filereader(struct rc_hash_filereader* reader)
{
  /* initialize with defaults first */
  g_filereader_funcs.open = filereader_open;
  g_filereader_funcs.seek = filereader_seek;
  g_filereader_funcs.tell = filereader_tell;
  g_filereader_funcs.read = filereader_read;
  g_filereader_funcs.close = filereader_close;
  g_filereader_funcs.dir_open = filereader_dir_open;
  g_filereader_funcs.dir_next = filereader_dir_next;
  g_filereader_funcs.is_entry_dir = filereader_is_entry_dir;
  g_filereader_funcs.dir_close = filereader_dir_close;

  /* hook up any provided custom handlers */
  if (reader) {
    if (reader->open)
      g_filereader_funcs.open = reader->open;

    if (reader->seek)
      g_filereader_funcs.seek = reader->seek;

    if (reader->tell)
      g_filereader_funcs.tell = reader->tell;

    if (reader->read)
      g_filereader_funcs.read = reader->read;

    if (reader->close)
      g_filereader_funcs.close = reader->close;

    if (reader->dir_open)
      g_filereader_funcs.dir_open = reader->dir_open;

    if (reader->dir_next)
      g_filereader_funcs.dir_next = reader->dir_next;

    if (reader->is_entry_dir)
      g_filereader_funcs.is_entry_dir = reader->is_entry_dir;

    if (reader->dir_close)
      g_filereader_funcs.dir_close = reader->dir_close;
  }

  g_filereader = &g_filereader_funcs;
}

void* rc_file_open(const rc_hash_iterator_t* iterator, const char* path)
{
  void* handle = NULL;

  if (!iterator->callbacks.filereader.open) {
    rc_hash_iterator_error(iterator, "No callback registered for opening files");
  } else {
    handle = iterator->callbacks.filereader.open(path);
    if (handle)
      rc_hash_iterator_verbose_formatted(iterator, "Opened %s", rc_path_get_filename(path));
  }

  return handle;
}

void rc_file_seek(const rc_hash_iterator_t* iterator, void* file_handle, int64_t offset, int origin)
{
  if (iterator->callbacks.filereader.seek)
    iterator->callbacks.filereader.seek(file_handle, offset, origin);
}

int64_t rc_file_tell(const rc_hash_iterator_t* iterator, void* file_handle)
{
  return iterator->callbacks.filereader.tell ? iterator->callbacks.filereader.tell(file_handle) : 0;
}

size_t rc_file_read(const rc_hash_iterator_t* iterator, void* file_handle, void* buffer, int requested_bytes)
{
  return iterator->callbacks.filereader.read ? iterator->callbacks.filereader.read(file_handle, buffer, requested_bytes) : 0;
}

void rc_file_close(const rc_hash_iterator_t* iterator, void* file_handle)
{
  if (iterator->callbacks.filereader.close)
    iterator->callbacks.filereader.close(file_handle);
}

int64_t rc_file_size(const rc_hash_iterator_t* iterator, const char* path)
{
  int64_t size = 0;

  /* don't use rc_file_open to avoid log statements */
  if (!iterator->callbacks.filereader.open) {
    rc_hash_iterator_error(iterator, "No callback registered for opening files");
  } else {
    void* handle = iterator->callbacks.filereader.open(path);
    if (handle) {
      rc_file_seek(iterator, handle, 0, SEEK_END);
      size = rc_file_tell(iterator, handle);
      rc_file_close(iterator, handle);
    }
  }

  return size;
}

void* rc_dir_open(const rc_hash_iterator_t* iterator, const char* path)
{
  void* handle = NULL;

  if (!iterator->callbacks.filereader.dir_open) {
    rc_hash_iterator_error(iterator, "No callback registered for opening directories");
  }
  else {
    handle = iterator->callbacks.filereader.dir_open(path);
    if (handle)
      rc_hash_iterator_verbose_formatted(iterator, "Opened directory %s", path);
  }

  return handle;
}

int rc_dir_next(const rc_hash_iterator_t* iterator, void* dir_handle, char filename[], int filename_size)
{
  if (iterator->callbacks.filereader.dir_next)
    return iterator->callbacks.filereader.dir_next(dir_handle, filename, (size_t)filename_size);

  return 0;
}

int rc_dir_is_entry_dir(const rc_hash_iterator_t* iterator, void* dir_handle)
{
  if (iterator->callbacks.filereader.is_entry_dir)
    return iterator->callbacks.filereader.is_entry_dir(dir_handle);

  return 0;
}

void rc_dir_close(const rc_hash_iterator_t* iterator, void* dir_handle)
{
  if (iterator->callbacks.filereader.dir_close)
    iterator->callbacks.filereader.dir_close(dir_handle);
}

/* ===================================================== */

const char* rc_path_get_filename(const char* path)
{
  const char* ptr = path + strlen(path);
  do {
    if (ptr[-1] == '/' || ptr[-1] == '\\')
      break;

    --ptr;
  } while (ptr > path);

  return ptr;
}

const char* rc_path_get_extension(const char* path)
{
  const char* ptr = path + strlen(path);
  do {
    if (ptr[-1] == '.')
      return ptr;

    --ptr;
  } while (ptr > path);

  return path + strlen(path);
}

int rc_path_compare_extension(const char* path, const char* ext)
{
  const size_t path_len = path ? strlen(path) : 0;
  const size_t ext_len = ext ? strlen(ext) : 0;
  const char* ptr = path + path_len - ext_len;
  if (path_len < ext_len + 2) /* path must be at least two chars longer then ext: 'a.ext' */
    return 0;

  if (ptr[-1] != '.')
    return 0;

  if (memcmp(ptr, ext, ext_len) == 0)
    return 1;

  do {
    if (tolower(*ptr) != *ext)
      return 0;

    ++ext;
    ++ptr;
  } while (*ptr);

  return 1;
}

/* ===================================================== */

void rc_hash_byteswap16(uint8_t* buffer, const uint8_t* stop)
{
  uint32_t* ptr = (uint32_t*)buffer;
  const uint32_t* stop32 = (const uint32_t*)stop;
  while (ptr < stop32) {
    uint32_t temp = *ptr;
    temp = (temp & 0xFF00FF00) >> 8 |
           (temp & 0x00FF00FF) << 8;
    *ptr++ = temp;
  }
}

void rc_hash_byteswap32(uint8_t* buffer, const uint8_t* stop)
{
  uint32_t* ptr = (uint32_t*)buffer;
  const uint32_t* stop32 = (const uint32_t*)stop;
  while (ptr < stop32) {
    uint32_t temp = *ptr;
    temp = (temp & 0xFF000000) >> 24 |
           (temp & 0x00FF0000) >> 8 |
           (temp & 0x0000FF00) << 8 |
           (temp & 0x000000FF) << 24;
    *ptr++ = temp;
  }
}

int rc_hash_finalize(const rc_hash_iterator_t* iterator, md5_state_t* md5, char hash[33])
{
  md5_byte_t digest[16];

  md5_finish(md5, digest);

  /* NOTE: sizeof(hash) is 4 because it's still treated like a pointer, despite specifying a size */
  snprintf(hash, 33, "%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x",
    digest[0], digest[1], digest[2], digest[3], digest[4], digest[5], digest[6], digest[7],
    digest[8], digest[9], digest[10], digest[11], digest[12], digest[13], digest[14], digest[15]
  );

  rc_hash_iterator_verbose_formatted(iterator, "Generated hash %s", hash);

  return 1;
}

int rc_hash_buffer(char hash[33], const uint8_t* buffer, size_t buffer_size, const rc_hash_iterator_t* iterator)
{
  md5_state_t md5;

  if (buffer_size > MAX_BUFFER_SIZE)
    buffer_size = MAX_BUFFER_SIZE;

  md5_init(&md5);

  md5_append(&md5, buffer, (int)buffer_size);

  rc_hash_iterator_verbose_formatted(iterator, "Hashing %u byte buffer", (unsigned)buffer_size);

  return rc_hash_finalize(iterator, &md5, hash);
}

#if !defined(RC_HASH_NO_ROM) || !defined(RC_HASH_NO_ENCRYPTED)

struct rc_buffered_file
{
  const uint8_t* read_ptr;
  const uint8_t* data;
  size_t data_size;
};

static struct rc_buffered_file rc_buffered_file;

static void* rc_file_open_buffered_file(const char* path)
{
  struct rc_buffered_file* handle = (struct rc_buffered_file*)malloc(sizeof(struct rc_buffered_file));
  (void)path;

  if (handle)
    memcpy(handle, &rc_buffered_file, sizeof(rc_buffered_file));

  return handle;
}

static void rc_file_seek_buffered_file(void* file_handle, int64_t offset, int origin)
{
  struct rc_buffered_file* buffered_file = (struct rc_buffered_file*)file_handle;
  switch (origin) {
    case SEEK_SET: buffered_file->read_ptr = buffered_file->data + offset; break;
    case SEEK_CUR: buffered_file->read_ptr += offset; break;
    case SEEK_END: buffered_file->read_ptr = buffered_file->data + buffered_file->data_size + offset; break;
  }

  if (buffered_file->read_ptr < buffered_file->data)
    buffered_file->read_ptr = buffered_file->data;
  else if (buffered_file->read_ptr > buffered_file->data + buffered_file->data_size)
    buffered_file->read_ptr = buffered_file->data + buffered_file->data_size;
}

static int64_t rc_file_tell_buffered_file(void* file_handle)
{
  struct rc_buffered_file* buffered_file = (struct rc_buffered_file*)file_handle;
  return (buffered_file->read_ptr - buffered_file->data);
}

static size_t rc_file_read_buffered_file(void* file_handle, void* buffer, size_t requested_bytes)
{
  struct rc_buffered_file* buffered_file = (struct rc_buffered_file*)file_handle;
  const int64_t remaining = buffered_file->data_size - (buffered_file->read_ptr - buffered_file->data);
  if ((int)requested_bytes > remaining)
     requested_bytes = (int)remaining;

  memcpy(buffer, buffered_file->read_ptr, requested_bytes);
  buffered_file->read_ptr += requested_bytes;
  return requested_bytes;
}

static void rc_file_close_buffered_file(void* file_handle)
{
  free(file_handle);
}

static int rc_hash_file_from_buffer(char hash[33], uint32_t algorithm_id, const rc_hash_iterator_t* iterator)
{
  int result;

  rc_hash_iterator_t buffered_file_iterator;
  memset(&buffered_file_iterator, 0, sizeof(buffered_file_iterator));
  memcpy(&buffered_file_iterator.callbacks, &iterator->callbacks, sizeof(iterator->callbacks));
  buffered_file_iterator.userdata = iterator->userdata;

  buffered_file_iterator.callbacks.filereader.open = rc_file_open_buffered_file;
  buffered_file_iterator.callbacks.filereader.close = rc_file_close_buffered_file;
  buffered_file_iterator.callbacks.filereader.read = rc_file_read_buffered_file;
  buffered_file_iterator.callbacks.filereader.seek = rc_file_seek_buffered_file;
  buffered_file_iterator.callbacks.filereader.tell = rc_file_tell_buffered_file;
  buffered_file_iterator.path = "memory stream";

  rc_buffered_file.data = rc_buffered_file.read_ptr = iterator->buffer;
  rc_buffered_file.data_size = iterator->buffer_size;

  result = rc_hash_from_file(hash, algorithm_id, &buffered_file_iterator);

  buffered_file_iterator.path = NULL; /* prevent attempt to free static "memory stream" string */
  rc_hash_destroy_iterator(&buffered_file_iterator);
  return result;
}

#endif /* !defined(RC_HASH_NO_ROM) || !defined(RC_HASH_NO_ENCRYPT) */

static const char* rc_hash_algorithm_name(int algorithm_id)
{
  switch (algorithm_id) {
    case RC_HASH_ALG_FULL_FILE: return "full file";
    case RC_HASH_ALG_ZIP_ARCADE: return "Arcade";
    case RC_HASH_ALG_ROM_ARDUBOY: return "Arduboy";
    case RC_HASH_ALG_ZIP_ARDUBOYFX: return "Arduboy FX";
    case RC_HASH_ALG_ROM_DS: return "DS";
    case RC_HASH_ALG_ROM_N64: return "N64";
    case RC_HASH_ALG_ROM_NEOGEO: return "Neo Geo Arcade";
    case RC_HASH_ALG_ROM_NES: return "NES";
    case RC_HASH_ALG_ROM_PCE: return "PCE";
    case RC_HASH_ALG_ROM_SCV: return "SCV";
    case RC_HASH_ALG_ROM_SNES: return "SNES";
    case RC_HASH_ALG_DISC_3DO: return "3DO";
    case RC_HASH_ALG_DISC_DREAMCAST: return "Dreamcast";
    case RC_HASH_ALG_DISC_FMTOWNS: return "FM Towns";
    case RC_HASH_ALG_DISC_GAMECUBE: return "Gamecube";
    case RC_HASH_ALG_DISC_JAGUARCD: return "Jaguar CD";
    case RC_HASH_ALG_DISC_NEOGEOCD: return "Neo Geo CD";
    case RC_HASH_ALG_DISC_PCFX: return "PC-FX";
    case RC_HASH_ALG_DISC_PSX: return "PSX";
    case RC_HASH_ALG_DISC_PS2: return "PS2";
    case RC_HASH_ALG_DISC_PS3: return "PS3";
    case RC_HASH_ALG_DISC_PSP: return "PSP";
    case RC_HASH_ALG_DISC_SEGACD_SATURN: return "SegaCD/Saturn";
    case RC_HASH_ALG_DISC_WII: return "Wii";
    case RC_HASH_ALG_ZIP_MSDOS: return "MS-DOS";
    case RC_HASH_ALG_ZIP_ZEEBO: return "Zeebo";
    default: return "unknown";
  }
}

static int rc_hash_from_buffer(char hash[33], uint32_t algorithm_id, const rc_hash_iterator_t* iterator)
{
  switch (algorithm_id) {
    default:
      if (iterator->path) {
        const char* ext = rc_path_get_extension(iterator->path);
        if (strcasecmp(ext, "cue") == 0 ||
            strcasecmp(ext, "m3u") == 0 ||
            strcasecmp(ext, "iso") == 0 ||
            strcasecmp(ext, "chd") == 0) {
          /* These extensions are associated to CD media. If buffered data
           * was provided, ignore it and try to open the media directly. */
          if (rc_hash_from_file(hash, algorithm_id, iterator))
            return 1;
        }
      }

      return rc_hash_iterator_error_formatted(iterator, "Unsupported algorithm for buffer hash: %s", rc_hash_algorithm_name(algorithm_id));

    case RC_HASH_ALG_FULL_FILE:
      return rc_hash_buffer(hash, iterator->buffer, iterator->buffer_size, iterator);

#ifndef RC_HASH_NO_ROM
    case RC_HASH_ALG_ROM_ARDUBOY:
      return rc_hash_arduboy(hash, iterator);

    case RC_HASH_ALG_ROM_ATARI7800:
      return rc_hash_7800(hash, iterator);

    case RC_HASH_ALG_ROM_LYNX:
      return rc_hash_lynx(hash, iterator);

    case RC_HASH_ALG_ZIP_ARDUBOYFX:
    case RC_HASH_ALG_ROM_DS:
    case RC_HASH_ALG_ROM_N64:
      return rc_hash_file_from_buffer(hash, algorithm_id, iterator);

    case RC_HASH_ALG_ROM_NEOGEO:
      return rc_hash_neogeo_cart(hash, iterator);

    case RC_HASH_ALG_ROM_NES:
      return rc_hash_nes(hash, iterator);

    case RC_HASH_ALG_ROM_PCE: /* NOTE: does not support PCEngine CD */
      return rc_hash_pce(hash, iterator);

    case RC_HASH_ALG_ROM_SCV:
      return rc_hash_scv(hash, iterator);

    case RC_HASH_ALG_ROM_SNES:
      return rc_hash_snes(hash, iterator);
#endif

#ifndef RC_HASH_NO_ENCRYPTED
    case RC_HASH_ALG_ENC_3DS:
      return rc_hash_file_from_buffer(hash, algorithm_id, iterator);
#endif
  }
}

int rc_hash_whole_file(char hash[33], const rc_hash_iterator_t* iterator)
{
  md5_state_t md5;
  uint8_t* buffer;
  int64_t size;
  const size_t buffer_size = 65536;
  void* file_handle;
  size_t remaining;
  int result = 0;

  file_handle = rc_file_open(iterator, iterator->path);
  if (!file_handle)
    return rc_hash_iterator_error(iterator, "Could not open file");

  rc_file_seek(iterator, file_handle, 0, SEEK_END);
  size = rc_file_tell(iterator, file_handle);

  if (size > MAX_BUFFER_SIZE) {
    rc_hash_iterator_verbose_formatted(iterator, "Hashing first %u bytes (of %u bytes) of %s", MAX_BUFFER_SIZE, (unsigned)size, rc_path_get_filename(iterator->path));
    remaining = MAX_BUFFER_SIZE;
  }
  else {
    rc_hash_iterator_verbose_formatted(iterator, "Hashing %s (%u bytes)", rc_path_get_filename(iterator->path), (unsigned)size);
    remaining = (size_t)size;
  }

  md5_init(&md5);

  buffer = (uint8_t*)malloc(buffer_size);
  if (buffer) {
    rc_file_seek(iterator, file_handle, 0, SEEK_SET);
    while (remaining >= buffer_size) {
      rc_file_read(iterator, file_handle, buffer, (int)buffer_size);
      md5_append(&md5, buffer, (int)buffer_size);
      remaining -= buffer_size;
    }

    if (remaining > 0) {
      rc_file_read(iterator, file_handle, buffer, (int)remaining);
      md5_append(&md5, buffer, (int)remaining);
    }

    free(buffer);
    result = rc_hash_finalize(iterator, &md5, hash);
  }

  rc_file_close(iterator, file_handle);
  return result;
}

int rc_hash_buffered_file(char hash[33], uint32_t algorithm_id, const rc_hash_iterator_t* iterator)
{
  uint8_t* buffer;
  int64_t size;
  int result = 0;
  void* file_handle;

  file_handle = rc_file_open(iterator, iterator->path);
  if (!file_handle)
    return rc_hash_iterator_error(iterator, "Could not open file");

  rc_file_seek(iterator, file_handle, 0, SEEK_END);
  size = rc_file_tell(iterator, file_handle);

  if (size > MAX_BUFFER_SIZE) {
    rc_hash_iterator_verbose_formatted(iterator, "Buffering first %u bytes (of %d bytes) of %s", MAX_BUFFER_SIZE, (unsigned)size, rc_path_get_filename(iterator->path));
    size = MAX_BUFFER_SIZE;
  }
  else {
    rc_hash_iterator_verbose_formatted(iterator, "Buffering %s (%d bytes)", rc_path_get_filename(iterator->path), (unsigned)size);
  }

  buffer = (uint8_t*)malloc((size_t)size);
  if (buffer) {
    rc_hash_iterator_t buffer_iterator;
    memset(&buffer_iterator, 0, sizeof(buffer_iterator));
    memcpy(&buffer_iterator.callbacks, &iterator->callbacks, sizeof(iterator->callbacks));
    buffer_iterator.userdata = iterator->userdata;
    buffer_iterator.path = iterator->path;
    buffer_iterator.buffer = buffer;
    buffer_iterator.buffer_size = (size_t)size;

    rc_file_seek(iterator, file_handle, 0, SEEK_SET);
    rc_file_read(iterator, file_handle, buffer, (int)size);

    result = rc_hash_from_buffer(hash, algorithm_id, &buffer_iterator);

    free(buffer);
  }

  rc_file_close(iterator, file_handle);
  return result;
}

static int rc_hash_path_is_absolute(const char* path)
{
  if (!path[0])
    return 0;

  /* "/path/to/file" or "\path\to\file" */
  if (path[0] == '/' || path[0] == '\\')
    return 1;

  /* "C:\path\to\file" */
  if (path[1] == ':' && path[2] == '\\')
    return 1;

  /* "scheme:/path/to/file" */
  while (*path) {
    if (path[0] == ':' && path[1] == '/')
      return 1;

    ++path;
  }

  return 0;
}

static const char* rc_hash_get_first_item_from_playlist(const rc_hash_iterator_t* iterator) {
  char buffer[1024];
  char* disc_path;
  char* ptr, *start, *next;
  size_t num_read, path_len, file_len;
  void* file_handle;

  file_handle = rc_file_open(iterator, iterator->path);
  if (!file_handle) {
    rc_hash_iterator_error(iterator, "Could not open playlist");
    return NULL;
  }

  num_read = rc_file_read(iterator, file_handle, buffer, sizeof(buffer) - 1);
  buffer[num_read] = '\0';

  rc_file_close(iterator, file_handle);

  ptr = start = buffer;
  do {
    /* ignore empty and commented lines */
    while (*ptr == '#' || *ptr == '\r' || *ptr == '\n') {
      while (*ptr && *ptr != '\n')
        ++ptr;
      if (*ptr)
        ++ptr;
    }

    /* find and extract the current line */
    start = ptr;
    while (*ptr && *ptr != '\n')
      ++ptr;
    next = ptr;

    /* remove trailing whitespace - especially '\r' */
    while (ptr > start && isspace((unsigned char)ptr[-1]))
      --ptr;

    /* if we found a non-empty line, break out of the loop to process it */
    file_len = ptr - start;
    if (file_len)
      break;

    /* did we reach the end of the file? */
    if (!*next)
      return NULL;

    /* if the line only contained whitespace, keep searching */
    ptr = next + 1;
  } while (1);

  rc_hash_iterator_verbose_formatted(iterator, "Extracted %.*s from playlist", (int)file_len, start);

  start[file_len++] = '\0';
  if (rc_hash_path_is_absolute(start))
    path_len = 0;
  else
    path_len = rc_path_get_filename(iterator->path) - iterator->path;

  disc_path = (char*)malloc(path_len + file_len + 1);
  if (!disc_path)
    return NULL;

  if (path_len)
    memcpy(disc_path, iterator->path, path_len);

  memcpy(&disc_path[path_len], start, file_len);
  return disc_path;
}

static int rc_hash_from_file(char hash[33], int algorithm_id, const rc_hash_iterator_t* iterator)
{
  switch (algorithm_id) {
    default:
      return rc_hash_iterator_error_formatted(iterator, "Unsupported algorithm for file hash: %s", rc_hash_algorithm_name(algorithm_id));

    case RC_HASH_ALG_FULL_FILE:
      /* Generic whole-file hash. Don't buffer. */
      return rc_hash_whole_file(hash, iterator);

#ifndef RC_HASH_NO_ROM
    case RC_HASH_ALG_ROM_DS:
      return rc_hash_nintendo_ds(hash, iterator);

    case RC_HASH_ALG_ROM_N64:
      return rc_hash_n64(hash, iterator);

    case RC_HASH_ALG_ROM_NEOGEO:
      return rc_hash_neogeo_cart(hash, iterator);

    case RC_HASH_ALG_ROM_ARDUBOY:
    case RC_HASH_ALG_ROM_ATARI7800:
    case RC_HASH_ALG_ROM_LYNX:
    case RC_HASH_ALG_ROM_NES:
    case RC_HASH_ALG_ROM_PCE:
    case RC_HASH_ALG_ROM_SCV:
    case RC_HASH_ALG_ROM_SNES:
      /* Additional logic whole-file hash. Buffer then call rc_hash_generate_from_buffer. */
      return rc_hash_buffered_file(hash, algorithm_id, iterator);
#endif

#ifndef RC_HASH_NO_DISC
    case RC_HASH_ALG_DISC_3DO:
      return rc_hash_3do(hash, iterator);

    case RC_HASH_ALG_DISC_DREAMCAST:
      return rc_hash_dreamcast(hash, iterator);

    case RC_HASH_ALG_DISC_FMTOWNS:
      return rc_hash_fmtowns(hash, iterator);

    case RC_HASH_ALG_DISC_GAMECUBE:
      return rc_hash_gamecube(hash, iterator);

    case RC_HASH_ALG_DISC_JAGUARCD:
      return rc_hash_jaguar_cd(hash, iterator);

    case RC_HASH_ALG_DISC_NEOGEOCD:
        return rc_hash_neogeo_cd(hash, iterator);

    case RC_HASH_ALG_DISC_PCENGINECD:
      return rc_hash_pce_cd(hash, iterator);

    case RC_HASH_ALG_DISC_PCFX:
      return rc_hash_pcfx_cd(hash, iterator);

    case RC_HASH_ALG_DISC_PSX:
      return rc_hash_psx(hash, iterator);

    case RC_HASH_ALG_DISC_PS2:
      return rc_hash_ps2(hash, iterator);

    case RC_HASH_ALG_DISC_PS3:
      return rc_hash_ps3(hash, iterator);

    case RC_HASH_ALG_DISC_PSP:
      return rc_hash_psp(hash, iterator);

    case RC_HASH_ALG_DISC_SEGACD_SATURN:
      return rc_hash_sega_cd(hash, iterator);

    case RC_HASH_ALG_DISC_WII:
      return rc_hash_wii(hash, iterator);
#endif

#ifndef RC_HASH_NO_ENCRYPTED
    case RC_HASH_ALG_ENC_3DS:
      return rc_hash_nintendo_3ds(hash, iterator);
#endif

#ifndef RC_HASH_NO_ZIP
    case RC_HASH_ALG_ZIP_ARCADE:
      return rc_hash_arcade(hash, iterator);

    case RC_HASH_ALG_ZIP_ARDUBOYFX:
      return rc_hash_arduboyfx(hash, iterator);

    case RC_HASH_ALG_ZIP_MSDOS:
      return rc_hash_ms_dos(hash, iterator);

    case RC_HASH_ALG_ZIP_ZEEBO:
      return rc_hash_zeebo(hash, iterator);
#endif
  }
}

static void rc_hash_initialize_iterator_from_path(rc_hash_iterator_t* iterator, const char* path);

void rc_hash_merge_callbacks(rc_hash_iterator_t* iterator, const rc_hash_callbacks_t* callbacks)
{
  if (callbacks->verbose_message)
    iterator->callbacks.verbose_message = callbacks->verbose_message;
  if (callbacks->error_message)
    iterator->callbacks.error_message = callbacks->error_message;

  if (callbacks->filereader.open)
    memcpy(&iterator->callbacks.filereader, &callbacks->filereader, sizeof(callbacks->filereader));

#ifndef RC_HASH_NO_DISC
  if (callbacks->cdreader.open_track)
    memcpy(&iterator->callbacks.cdreader, &callbacks->cdreader, sizeof(callbacks->cdreader));
#endif

#ifndef RC_HASH_NO_ENCRYPTED
  if (callbacks->encryption.get_3ds_cia_normal_key)
    iterator->callbacks.encryption.get_3ds_cia_normal_key = callbacks->encryption.get_3ds_cia_normal_key;
  if (callbacks->encryption.get_3ds_ncch_normal_keys)
    iterator->callbacks.encryption.get_3ds_ncch_normal_keys = callbacks->encryption.get_3ds_ncch_normal_keys;
#endif
}

static void rc_hash_reset_iterator(rc_hash_iterator_t* iterator) {
  memset(iterator, 0, sizeof(*iterator));
  iterator->index = -1;

  if (g_verbose_message_callback)
    iterator->callbacks.verbose_message = rc_hash_call_g_verbose_message_callback;
  if (g_error_message_callback)
    iterator->callbacks.error_message = rc_hash_call_g_error_message_callback;

  if (g_filereader) {
    memcpy(&iterator->callbacks.filereader, g_filereader, sizeof(*g_filereader));
  } else if (!iterator->callbacks.filereader.open) {
    iterator->callbacks.filereader.open = filereader_open;
    iterator->callbacks.filereader.close = filereader_close;
    iterator->callbacks.filereader.seek = filereader_seek;
    iterator->callbacks.filereader.tell = filereader_tell;
    iterator->callbacks.filereader.read = filereader_read;
    iterator->callbacks.filereader.dir_open = filereader_dir_open;
    iterator->callbacks.filereader.dir_next = filereader_dir_next;
    iterator->callbacks.filereader.is_entry_dir = filereader_is_entry_dir;
    iterator->callbacks.filereader.dir_close = filereader_dir_close;
  }

#ifndef RC_HASH_NO_DISC
  rc_hash_reset_iterator_disc(iterator);
#endif

#ifndef RC_HASH_NO_ENCRYPTED
  rc_hash_reset_iterator_encrypted(iterator);
#endif
}

static void rc_hash_initialize_iterator_single(rc_hash_iterator_t* iterator, int data) {
  iterator->algorithms[0] = (uint8_t)data;
}

static void rc_hash_initialize_iterator_bin(rc_hash_iterator_t* iterator, int data) {
  (void)data;

  if (iterator->buffer_size == 0) {
    /* raw bin file may be a CD track. if it's more than 32MB, try a CD hash. */
    const int64_t size = rc_file_size(iterator, iterator->path);
    if (size > 32 * 1024 * 1024) {
      iterator->algorithms[0] = RC_HASH_ALG_DISC_3DO; /* 4DO supports directly opening the bin file */
      iterator->algorithms[1] = RC_HASH_ALG_DISC_PSX; /* PCSX ReARMed supports directly opening the bin file */
      iterator->algorithms[2] = RC_HASH_ALG_DISC_PS2; /* PCSX2 supports directly opening the bin file */
      iterator->algorithms[3] = RC_HASH_ALG_DISC_SEGACD_SATURN; /* Genesis Plus GX supports directly opening the bin file */

      /* fallback to full file hash. */
      iterator->algorithms[4] = RC_HASH_ALG_FULL_FILE;
      return;
    }
  }

  /* bin is associated with MegaDrive, Sega32X, Atari 2600, Watara Supervision, MegaDuck,
   * Fairchild Channel F, Arcadia 2001, Interton VC 4000, FM Towns, and Super Cassette Vision.
   * They all use full file hashes. */
  iterator->algorithms[0] = RC_HASH_ALG_FULL_FILE;
}

static void rc_hash_initialize_iterator_chd(rc_hash_iterator_t* iterator, int data) {
  (void)data;

  iterator->algorithms[0] = RC_HASH_ALG_DISC_PSX;
  iterator->algorithms[1] = RC_HASH_ALG_DISC_PS2;
  iterator->algorithms[2] = RC_HASH_ALG_DISC_DREAMCAST;
  iterator->algorithms[3] = RC_HASH_ALG_DISC_SEGACD_SATURN; /* ASSERT: handles both Sega CD and Saturn */
  iterator->algorithms[4] = RC_HASH_ALG_DISC_PSP;
  iterator->algorithms[5] = RC_HASH_ALG_DISC_PS3;
  iterator->algorithms[6] = RC_HASH_ALG_DISC_PCENGINECD;
  iterator->algorithms[7] = RC_HASH_ALG_DISC_3DO;
  iterator->algorithms[8] = RC_HASH_ALG_DISC_NEOGEOCD;
  iterator->algorithms[9] = RC_HASH_ALG_DISC_PCFX;
  iterator->algorithms[10] = RC_HASH_ALG_DISC_FMTOWNS;
}

static void rc_hash_initialize_iterator_cue(rc_hash_iterator_t* iterator, int data) {
  (void)data;

  iterator->algorithms[0] = RC_HASH_ALG_DISC_PSX;
  iterator->algorithms[1] = RC_HASH_ALG_DISC_PS2;
  iterator->algorithms[2] = RC_HASH_ALG_DISC_DREAMCAST;
  iterator->algorithms[3] = RC_HASH_ALG_DISC_SEGACD_SATURN; /* ASSERT: handles both Sega CD and Saturn */
  iterator->algorithms[4] = RC_HASH_ALG_DISC_PCENGINECD;
  iterator->algorithms[5] = RC_HASH_ALG_DISC_3DO;
  iterator->algorithms[6] = RC_HASH_ALG_DISC_PCFX;
  iterator->algorithms[7] = RC_HASH_ALG_DISC_NEOGEOCD;
  iterator->algorithms[8] = RC_HASH_ALG_DISC_JAGUARCD;
  iterator->algorithms[9] = RC_HASH_ALG_DISC_FMTOWNS;
}

static void rc_hash_initialize_iterator_iso(rc_hash_iterator_t* iterator, int data) {
  (void)data;

  iterator->algorithms[0] = RC_HASH_ALG_DISC_PS2;
  iterator->algorithms[1] = RC_HASH_ALG_DISC_PSP;
  iterator->algorithms[2] = RC_HASH_ALG_DISC_PS3;
  iterator->algorithms[3] = RC_HASH_ALG_DISC_3DO;
  iterator->algorithms[4] = RC_HASH_ALG_DISC_SEGACD_SATURN; /* ASSERT: handles both Sega CD and Saturn */
  iterator->algorithms[5] = RC_HASH_ALG_DISC_GAMECUBE;
  iterator->algorithms[6] = RC_HASH_ALG_DISC_WII;
  iterator->algorithms[7] = RC_HASH_ALG_DISC_FMTOWNS;
}

static void rc_hash_initialize_iterator_m3u(rc_hash_iterator_t* iterator, int data) {
  const char* first_file_path;

  (void)data;

  /* rc_hash_get_first_item_from_playlist will return an allocated string or NULL. */
  first_file_path = rc_hash_get_first_item_from_playlist(iterator);
  if (!first_file_path) /* did not find a disc */
    return;

  /* release the m3u path and replace with the first file path */
  free((void*)iterator->path);
  iterator->path = first_file_path; /* assert: already malloc'd; don't need to strdup */

  iterator->buffer = NULL; /* ignore buffer; assume it's the m3u contents */

  rc_hash_initialize_iterator_from_path(iterator, iterator->path);
}

static void rc_hash_initialize_iterator_zip(rc_hash_iterator_t* iterator, int data) {
  (void)data;

#ifndef RC_HASH_NO_ZIP
  iterator->algorithms[0] = RC_HASH_ALG_ZIP_ARCADE;
  iterator->algorithms[1] = RC_HASH_ALG_ZIP_ZEEBO;
#endif
}

static const rc_hash_iterator_ext_handler_entry_t rc_hash_iterator_ext_handlers[] = {
  { "2d", rc_hash_initialize_iterator_single, RC_HASH_ALG_FULL_FILE }, /* Sharp X1 floppy */
  { "3ds", rc_hash_initialize_iterator_single, RC_HASH_ALG_ENC_3DS }, /* 3DS decrypted ROM */
  { "3dsx", rc_hash_initialize_iterator_single, RC_HASH_ALG_ENC_3DS }, /* 3DS Homebrew */
  { "83g", rc_hash_initialize_iterator_single, RC_HASH_ALG_FULL_FILE }, /* TI-83 package http://tibasicdev.wikidot.com/file-extensions */
  { "83p", rc_hash_initialize_iterator_single, RC_HASH_ALG_FULL_FILE }, /* TI-83 program */
  { "a26", rc_hash_initialize_iterator_single, RC_HASH_ALG_FULL_FILE }, /* Atari 2600 ROM */
  { "a52", rc_hash_initialize_iterator_single, RC_HASH_ALG_FULL_FILE }, /* Atari 5200 ROM */
  { "a78", rc_hash_initialize_iterator_single, RC_HASH_ALG_ROM_ATARI7800 }, /* Atari 7800 ROM */
  { "app", rc_hash_initialize_iterator_single, RC_HASH_ALG_ENC_3DS }, /* 3DS standalone app */
  { "arduboy", rc_hash_initialize_iterator_single, RC_HASH_ALG_ZIP_ARDUBOYFX }, /* Arduboy FX package */
  { "axf", rc_hash_initialize_iterator_single, RC_HASH_ALG_ENC_3DS }, /* 3DS standalone app */
  { "bin", rc_hash_initialize_iterator_bin, 0 },
  { "bs", rc_hash_initialize_iterator_single, RC_HASH_ALG_ROM_SNES }, /* SNES Satellaview ROM */
  { "cart", rc_hash_initialize_iterator_single, RC_HASH_ALG_ROM_SCV }, /* Super Cassette Vision package */
  { "cas", rc_hash_initialize_iterator_single, RC_HASH_ALG_FULL_FILE }, /* MSX casette image */
  { "cci", rc_hash_initialize_iterator_single, RC_HASH_ALG_ENC_3DS }, /* 3DS ROM */
  { "chd", rc_hash_initialize_iterator_chd, 0 },
  { "chf", rc_hash_initialize_iterator_single, RC_HASH_ALG_FULL_FILE }, /* Fairchild Channel F ROM */
  { "cia", rc_hash_initialize_iterator_single, RC_HASH_ALG_ENC_3DS }, /* 3DS installable package */
  { "col", rc_hash_initialize_iterator_single, RC_HASH_ALG_FULL_FILE }, /* Colecovision ROM */
  { "csw", rc_hash_initialize_iterator_single, RC_HASH_ALG_FULL_FILE }, /* ZX Spectrum tape image */
  { "cue", rc_hash_initialize_iterator_cue, 0 },
  { "cxi", rc_hash_initialize_iterator_single, RC_HASH_ALG_ENC_3DS }, /* 3DS executable image */
  { "d64", rc_hash_initialize_iterator_single, RC_HASH_ALG_FULL_FILE }, /* Commodore 64 disk */
  { "d88", rc_hash_initialize_iterator_single, RC_HASH_ALG_FULL_FILE }, /* PC-8800 / Sharp X1 / FM Towns disk */
  { "dosz", rc_hash_initialize_iterator_single, RC_HASH_ALG_ZIP_MSDOS }, /* MS-DOS package */
  { "dsk", rc_hash_initialize_iterator_single, RC_HASH_ALG_FULL_FILE }, /* Apple II / Amstrad / MSX / ZX Spectrum disk */
  { "elf", rc_hash_initialize_iterator_single, RC_HASH_ALG_ENC_3DS }, /* 3DS program */
  { "fd", rc_hash_initialize_iterator_single, RC_HASH_ALG_FULL_FILE }, /* Thompson TO-8 disk */
  { "fds", rc_hash_initialize_iterator_single, RC_HASH_ALG_ROM_NES }, /* Famicon Disk System disk */
  { "fig", rc_hash_initialize_iterator_single, RC_HASH_ALG_ROM_SNES }, /* SNES headered ROM */
  { "gb", rc_hash_initialize_iterator_single, RC_HASH_ALG_FULL_FILE }, /* GameBoy ROM */
  { "gba", rc_hash_initialize_iterator_single, RC_HASH_ALG_FULL_FILE }, /* GameBoy Advance ROM */
  { "gbc", rc_hash_initialize_iterator_single, RC_HASH_ALG_FULL_FILE }, /* GameBoy Color ROM */
  { "gdi", rc_hash_initialize_iterator_single, RC_HASH_ALG_DISC_DREAMCAST }, /* Dreamcast index file */
  { "gg", rc_hash_initialize_iterator_single, RC_HASH_ALG_FULL_FILE }, /* GameGear ROM */
  { "hdm", rc_hash_initialize_iterator_single, RC_HASH_ALG_FULL_FILE }, /* FM Towns disk */
  { "hex", rc_hash_initialize_iterator_single, RC_HASH_ALG_ROM_ARDUBOY }, /* Arduboy ROM */
  { "iso", rc_hash_initialize_iterator_iso, 0 },
  { "jag", rc_hash_initialize_iterator_single, RC_HASH_ALG_FULL_FILE }, /* Jaguar ROM */
  { "k7", rc_hash_initialize_iterator_single, RC_HASH_ALG_FULL_FILE }, /* Thompson TO-8 cassette */
  { "lnx", rc_hash_initialize_iterator_single, RC_HASH_ALG_ROM_LYNX }, /* Lynx ROM */
  { "m3u", rc_hash_initialize_iterator_m3u, 0 },
  { "m5", rc_hash_initialize_iterator_single, RC_HASH_ALG_FULL_FILE }, /* Thompson MO-5 ROM */
  { "m7", rc_hash_initialize_iterator_single, RC_HASH_ALG_FULL_FILE }, /* Thompson TO-8 ROM */
  { "md", rc_hash_initialize_iterator_single, RC_HASH_ALG_FULL_FILE }, /* MegaDrive ROM */
  { "min", rc_hash_initialize_iterator_single, RC_HASH_ALG_FULL_FILE }, /* Pokemon Mini ROM */
  { "mod", rc_hash_initialize_iterator_single, RC_HASH_ALG_ZIP_ZEEBO }, /* Extracted Zeebo package */
  { "mx1", rc_hash_initialize_iterator_single, RC_HASH_ALG_FULL_FILE }, /* MSX1 ROM */
  { "mx2", rc_hash_initialize_iterator_single, RC_HASH_ALG_FULL_FILE }, /* MSX2 ROM */
  { "n64", rc_hash_initialize_iterator_single, RC_HASH_ALG_ROM_N64 }, /* N64 little endian ROM */
  { "ndd", rc_hash_initialize_iterator_single, RC_HASH_ALG_ROM_N64 }, /* N64 DD disk */
  { "nds", rc_hash_initialize_iterator_single, RC_HASH_ALG_ROM_DS }, /* DS / DSi ROM */
  { "neo", rc_hash_initialize_iterator_single, RC_HASH_ALG_ROM_NEOGEO }, /* Neo Geo cart Geolith package */
  { "nes", rc_hash_initialize_iterator_single, RC_HASH_ALG_ROM_NES }, /* NES ROM */
  { "ngc", rc_hash_initialize_iterator_single, RC_HASH_ALG_FULL_FILE }, /* NeoGeo Pocket ROM */
  { "nib", rc_hash_initialize_iterator_single, RC_HASH_ALG_FULL_FILE }, /* Apple II / Commodore 64 disk */
  { "pbp", rc_hash_initialize_iterator_single, RC_HASH_ALG_DISC_PSP }, /* PSP homebrew */
  { "pce", rc_hash_initialize_iterator_single, RC_HASH_ALG_ROM_PCE }, /* PC Engine ROM */
  { "pgm", rc_hash_initialize_iterator_single, RC_HASH_ALG_FULL_FILE }, /* Elektor TV Games cassette */
  { "pzx", rc_hash_initialize_iterator_single, RC_HASH_ALG_FULL_FILE }, /* ZX Spectrum casette */
  { "ri", rc_hash_initialize_iterator_single, RC_HASH_ALG_FULL_FILE }, /* MSX ROM extension */
  { "rom", rc_hash_initialize_iterator_single, RC_HASH_ALG_FULL_FILE }, /* MSX / Thompsons TO-8 / Fairchild Channel F ROM */
  { "sap", rc_hash_initialize_iterator_single, RC_HASH_ALG_FULL_FILE }, /* Thompson TO-8 disk */
  { "scl", rc_hash_initialize_iterator_single, RC_HASH_ALG_FULL_FILE }, /* ZX Spectrum disk */
  { "sfc", rc_hash_initialize_iterator_single, RC_HASH_ALG_ROM_SNES }, /* SNES unheadered ROM */
  { "sg", rc_hash_initialize_iterator_single, RC_HASH_ALG_FULL_FILE }, /* SG-1000 ROM */
  { "sgx", rc_hash_initialize_iterator_single, RC_HASH_ALG_ROM_PCE }, /* PCEngine ROM */
  { "smc", rc_hash_initialize_iterator_single, RC_HASH_ALG_ROM_SNES }, /* SNES headered ROM */
  { "sms", rc_hash_initialize_iterator_single, RC_HASH_ALG_FULL_FILE }, /* MasterSystem ROM */
  { "sv", rc_hash_initialize_iterator_single, RC_HASH_ALG_FULL_FILE }, /* Watara Supervision ROM */
  { "swc", rc_hash_initialize_iterator_single, RC_HASH_ALG_ROM_SNES }, /* SNES headered ROM */
  { "tap", rc_hash_initialize_iterator_single, RC_HASH_ALG_FULL_FILE }, /* Oric / ZX Spectrum tape file */
  { "tic", rc_hash_initialize_iterator_single, RC_HASH_ALG_FULL_FILE }, /* TIC-80 ROM */
  { "trd", rc_hash_initialize_iterator_single, RC_HASH_ALG_FULL_FILE }, /* ZX Spectrum disk */
  { "tvc", rc_hash_initialize_iterator_single, RC_HASH_ALG_FULL_FILE }, /* Elektor TV Games ROM */
  { "tzx", rc_hash_initialize_iterator_single, RC_HASH_ALG_FULL_FILE }, /* ZX Spectrum tape */
  { "uze", rc_hash_initialize_iterator_single, RC_HASH_ALG_FULL_FILE }, /* Uzebox ROM */
  { "v64", rc_hash_initialize_iterator_single, RC_HASH_ALG_ROM_N64 }, /* N64 byte-swapped ROM */
  { "vb", rc_hash_initialize_iterator_single, RC_HASH_ALG_FULL_FILE }, /* VirtualBoy ROM */
  { "wad", rc_hash_initialize_iterator_single, RC_HASH_ALG_DISC_WII }, /* Wii installable package */
  { "wasm", rc_hash_initialize_iterator_single, RC_HASH_ALG_FULL_FILE }, /* WASM-4 ROM */
  { "woz", rc_hash_initialize_iterator_single, RC_HASH_ALG_FULL_FILE }, /* Apple II disk */
  { "wsc", rc_hash_initialize_iterator_single, RC_HASH_ALG_FULL_FILE }, /* WonderSwan ROM */
  { "z64", rc_hash_initialize_iterator_single, RC_HASH_ALG_ROM_N64 }, /* N64 big endian ROM */
  { "zip", rc_hash_initialize_iterator_zip, 0 }
};

const rc_hash_iterator_ext_handler_entry_t* rc_hash_get_iterator_ext_handlers(size_t* num_handlers) {
  *num_handlers = sizeof(rc_hash_iterator_ext_handlers) / sizeof(rc_hash_iterator_ext_handlers[0]);
  return rc_hash_iterator_ext_handlers;
}

static int rc_hash_iterator_find_handler(const void* left, const void* right) {
  const rc_hash_iterator_ext_handler_entry_t* left_handler =
    (const rc_hash_iterator_ext_handler_entry_t*)left;
  const rc_hash_iterator_ext_handler_entry_t* right_handler =
    (const rc_hash_iterator_ext_handler_entry_t*)right;

  return strcmp(left_handler->ext, right_handler->ext);
}

static void rc_hash_initialize_iterator_from_path(rc_hash_iterator_t* iterator, const char* path) {
  size_t num_handlers;
  const rc_hash_iterator_ext_handler_entry_t* handlers = rc_hash_get_iterator_ext_handlers(&num_handlers);
  const rc_hash_iterator_ext_handler_entry_t* handler;
  rc_hash_iterator_ext_handler_entry_t search;
  const char* ext = rc_path_get_extension(path);
  size_t index;

  /* Lowercase the extension as we copy it into the search object. */
  memset(&search, 0, sizeof(search));
  for (index = 0; index < sizeof(search.ext) - 1; ++index) {
    const int c = (int)ext[index];
    if (!c)
      break;

    search.ext[index] = (char)tolower(c);
  }

  /* Find the handler for the extension. */
  handler = (const rc_hash_iterator_ext_handler_entry_t*)
      bsearch(&search, handlers, num_handlers, sizeof(*handler), rc_hash_iterator_find_handler);

  if (handler) {
    handler->handler(iterator, handler->data);

    if (iterator->callbacks.verbose_message) {
      int count = 0;
      while (iterator->algorithms[count])
        ++count;

      rc_hash_iterator_verbose_formatted(iterator, "Found %d potential hash algorithms for %s file extension", count, ext);
    }
  }
  else {
    rc_hash_iterator_error_formatted(iterator, "No hash algorithm specified for %s file extension - trying full file hash", ext);

    /* If we didn't match the extension, just do a whole file hash. */
    if (!iterator->algorithms[0])
      iterator->algorithms[0] = RC_HASH_ALG_FULL_FILE;
  }
}

void rc_hash_initialize_iterator(rc_hash_iterator_t* iterator, const char* path, const uint8_t* buffer, size_t buffer_size)
{
  rc_hash_reset_iterator(iterator);
  iterator->buffer = buffer;
  iterator->buffer_size = buffer_size;

  if (path)
    iterator->path = strdup(path);
}

void rc_hash_destroy_iterator(rc_hash_iterator_t* iterator) {
  if (iterator->path) {
    free((void*)iterator->path);
    iterator->path = NULL;
  }

  iterator->buffer = NULL;
}

int rc_hash_iterate(char hash[33], rc_hash_iterator_t* iterator) {
  int next_algorithm;
  int result = 0;

  if (iterator->index == -1) {
    rc_hash_initialize_iterator_from_path(iterator, iterator->path);
    iterator->index = 0;
  }

  do {
    next_algorithm = iterator->algorithms[iterator->index];
    if (next_algorithm == 0) {
      hash[0] = '\0';
      break;
    }

    ++iterator->index;

    rc_hash_iterator_verbose_formatted(iterator, "Trying %s hash", rc_hash_algorithm_name(next_algorithm));

    if (iterator->buffer)
      result = rc_hash_from_buffer(hash, next_algorithm, iterator);
    else
      result = rc_hash_from_file(hash, next_algorithm, iterator);
  } while (!result);

  return result;
}

int rc_hash_get_algorithm(const rc_hash_iterator_t* iterator, uint32_t console_id) {
  switch (console_id) {
    case RC_CONSOLE_3DO:
      return RC_HASH_ALG_DISC_3DO;

    case RC_CONSOLE_ARCADE:
      /* .neo files (Geolith Neo Geo cart format) contain the actual ROM data,
       * so are content-hashed. Everything else (.zip/.7z) hashes by filename. */
      if (iterator->path && rc_path_compare_extension(iterator->path, "neo"))
        return RC_HASH_ALG_ROM_NEOGEO;
      if (iterator->buffer && iterator->buffer_size > 4 && memcmp(iterator->buffer, "NEO\1", 4) == 0)
        return RC_HASH_ALG_ROM_NEOGEO;

      return RC_HASH_ALG_ZIP_ARCADE;

    case RC_CONSOLE_ARDUBOY:
      if (iterator->path && rc_path_compare_extension(iterator->path, "arduboy"))
        return RC_HASH_ALG_ZIP_ARDUBOYFX;

      return RC_HASH_ALG_ROM_ARDUBOY;

    case RC_CONSOLE_ATARI_7800:
      return RC_HASH_ALG_ROM_ATARI7800;

    case RC_CONSOLE_ATARI_JAGUAR_CD:
      return RC_HASH_ALG_DISC_JAGUARCD;

    case RC_CONSOLE_ATARI_LYNX:
      return RC_HASH_ALG_ROM_LYNX;

    case RC_CONSOLE_DREAMCAST:
      return RC_HASH_ALG_DISC_DREAMCAST;

    case RC_CONSOLE_FM_TOWNS:
      if (iterator->path) {
        /* hdm and d88 are floppy images. just hash the whole file */
        if (rc_path_compare_extension(iterator->path, "hdm") || rc_path_compare_extension(iterator->path, "d88"))
          return RC_HASH_ALG_FULL_FILE;

        /* A bin less than 2MB (normally 1.2MB) is a floppy image. Assume anything
         * larger is a CD, though those should be loaded indirectly through a cue. */
        if (rc_path_compare_extension(iterator->path, "bin")) {
          size_t size = iterator->buffer_size;
          if (size == 0)
            size = (size_t)rc_file_size(iterator, iterator->path);

          if (size < 2 * 1024 * 1024)
            return RC_HASH_ALG_FULL_FILE;
        }
      }
      else if (iterator->buffer && iterator->buffer_size < 2 * 1024 * 1024) {
        /* A bin less than 2MB (normally 1.2MB) is a floppy image. */
        return RC_HASH_ALG_FULL_FILE;
      }

      return RC_HASH_ALG_DISC_FMTOWNS;

    case RC_CONSOLE_GAMECUBE:
      return RC_HASH_ALG_DISC_GAMECUBE;

    case RC_CONSOLE_MS_DOS:
      return RC_HASH_ALG_ZIP_MSDOS;

    case RC_CONSOLE_NEO_GEO_CD:
      return RC_HASH_ALG_DISC_NEOGEOCD;

    case RC_CONSOLE_FAMICOM_DISK_SYSTEM:
    case RC_CONSOLE_NINTENDO:
      return RC_HASH_ALG_ROM_NES;

    case RC_CONSOLE_NINTENDO_64:
      return RC_HASH_ALG_ROM_N64;

    case RC_CONSOLE_NINTENDO_DS:
    case RC_CONSOLE_NINTENDO_DSI:
      return RC_HASH_ALG_ROM_DS;

    case RC_CONSOLE_NINTENDO_3DS:
      return RC_HASH_ALG_ENC_3DS;

    case RC_CONSOLE_PC_ENGINE:
      return RC_HASH_ALG_ROM_PCE;

    case RC_CONSOLE_PC_ENGINE_CD:
      if (iterator->path && (rc_path_compare_extension(iterator->path, "cue") || rc_path_compare_extension(iterator->path, "chd")))
        return RC_HASH_ALG_DISC_PCENGINECD;

      return RC_HASH_ALG_FULL_FILE;

    case RC_CONSOLE_PCFX:
      return RC_HASH_ALG_DISC_PCFX;

    case RC_CONSOLE_PLAYSTATION:
      return RC_HASH_ALG_DISC_PSX;

    case RC_CONSOLE_PLAYSTATION_2:
      return RC_HASH_ALG_DISC_PS2;

    case RC_CONSOLE_PLAYSTATION_3:
      return RC_HASH_ALG_DISC_PS3;

    case RC_CONSOLE_PSP:
      return RC_HASH_ALG_DISC_PSP;

    case RC_CONSOLE_SATURN:
    case RC_CONSOLE_SEGA_CD:
      return RC_HASH_ALG_DISC_SEGACD_SATURN;

    case RC_CONSOLE_SUPER_CASSETTEVISION:
      return RC_HASH_ALG_ROM_SCV;

    case RC_CONSOLE_SUPER_NINTENDO:
      return RC_HASH_ALG_ROM_SNES;

    case RC_CONSOLE_WII:
      return RC_HASH_ALG_DISC_WII;

    case RC_CONSOLE_ZEEBO:
      return RC_HASH_ALG_ZIP_ZEEBO;

    default:
      return RC_HASH_ALG_FULL_FILE;
  }
}

int rc_hash_generate(char hash[33], uint32_t console_id, const rc_hash_iterator_t* iterator) {
  int algorithm_id;

  if (iterator->path && rc_path_compare_extension(iterator->path, "m3u")) {
    rc_hash_iterator_t local_iterator;
    int result = 0;

    rc_hash_iterator_verbose_formatted(iterator, "Processing playlist: %s", rc_path_get_filename(iterator->path));

    memcpy(&local_iterator, iterator, sizeof(local_iterator));
    local_iterator.buffer = NULL; /* ignore buffer; assume it's the m3u contents */

    local_iterator.path = rc_hash_get_first_item_from_playlist(&local_iterator);
    if (local_iterator.path)
      result = rc_hash_generate(hash, console_id, &local_iterator);

    rc_hash_destroy_iterator(&local_iterator);
    return result;
  }

  algorithm_id = rc_hash_get_algorithm(iterator, console_id);

  if (iterator->buffer)
    return rc_hash_from_buffer(hash, algorithm_id, iterator);

  return rc_hash_from_file(hash, algorithm_id, iterator);
}

int rc_hash_generate_from_buffer(char hash[33], uint32_t console_id, const uint8_t* buffer, size_t buffer_size) {
  int algorithm_id;
  rc_hash_iterator_t iterator;
  int result;

  rc_hash_reset_iterator(&iterator);
  iterator.buffer = buffer;
  iterator.buffer_size = buffer_size;

  algorithm_id = rc_hash_get_algorithm(&iterator, console_id);
  result = rc_hash_from_buffer(hash, algorithm_id, &iterator);

  rc_hash_destroy_iterator(&iterator);

  return result;
}

int rc_hash_generate_from_file(char hash[33], uint32_t console_id, const char* path){
  rc_hash_iterator_t iterator;
  int algorithm_id;
  int result = 0;

  rc_hash_reset_iterator(&iterator);
  iterator.path = path;

  if (path && rc_path_compare_extension(path, "m3u")) {
    const char* child;
    rc_hash_iterator_verbose_formatted(&iterator, "Processing playlist: %s", rc_path_get_filename(path));

    child = rc_hash_get_first_item_from_playlist(&iterator);
    if (!child) {
      rc_hash_iterator_error(&iterator, "Failed to get first item from playlist");
    } else {
      result = rc_hash_generate_from_file(hash, console_id, child);
      free((void*)child);
    }
  }
  else {
    algorithm_id = rc_hash_get_algorithm(&iterator, console_id);
    result = rc_hash_from_file(hash, algorithm_id, &iterator);
  }

  iterator.path = NULL; /* Prevent free since we didn't strdup */
  rc_hash_destroy_iterator(&iterator);
  return result;
}
