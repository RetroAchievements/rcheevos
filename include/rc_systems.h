#ifndef RC_SYSTEMS_H
#define RC_SYSTEMS_H

#include "rc_export.h"

#include <stdint.h>

RC_BEGIN_C_DECLS

/*****************************************************************************\
| Console identifiers                                                         |
\*****************************************************************************/

enum {
  RC_SYSTEM_UNKNOWN = 0,
  RC_SYSTEM_MEGA_DRIVE = 1,
  RC_SYSTEM_NINTENDO_64 = 2,
  RC_SYSTEM_SUPER_NINTENDO = 3,
  RC_SYSTEM_GAMEBOY = 4,
  RC_SYSTEM_GAMEBOY_ADVANCE = 5,
  RC_SYSTEM_GAMEBOY_COLOR = 6,
  RC_SYSTEM_NINTENDO = 7,
  RC_SYSTEM_PC_ENGINE = 8,
  RC_SYSTEM_SEGA_CD = 9,
  RC_SYSTEM_SEGA_32X = 10,
  RC_SYSTEM_MASTER_SYSTEM = 11,
  RC_SYSTEM_PLAYSTATION = 12,
  RC_SYSTEM_ATARI_LYNX = 13,
  RC_SYSTEM_NEOGEO_POCKET = 14,
  RC_SYSTEM_GAME_GEAR = 15,
  RC_SYSTEM_GAMECUBE = 16,
  RC_SYSTEM_ATARI_JAGUAR = 17,
  RC_SYSTEM_NINTENDO_DS = 18,
  RC_SYSTEM_WII = 19,
  RC_SYSTEM_WII_U = 20,
  RC_SYSTEM_PLAYSTATION_2 = 21,
  RC_SYSTEM_XBOX = 22,
  RC_SYSTEM_MAGNAVOX_ODYSSEY2 = 23,
  RC_SYSTEM_POKEMON_MINI = 24,
  RC_SYSTEM_ATARI_2600 = 25,
  RC_SYSTEM_MS_DOS = 26,
  RC_SYSTEM_ARCADE = 27,
  RC_SYSTEM_VIRTUAL_BOY = 28,
  RC_SYSTEM_MSX = 29,
  RC_SYSTEM_COMMODORE_64 = 30,
  RC_SYSTEM_ZX81 = 31,
  RC_SYSTEM_ORIC = 32,
  RC_SYSTEM_SG1000 = 33,
  RC_SYSTEM_VIC20 = 34,
  RC_SYSTEM_AMIGA = 35,
  RC_SYSTEM_ATARI_ST = 36,
  RC_SYSTEM_AMSTRAD_PC = 37,
  RC_SYSTEM_APPLE_II = 38,
  RC_SYSTEM_SATURN = 39,
  RC_SYSTEM_DREAMCAST = 40,
  RC_SYSTEM_PSP = 41,
  RC_SYSTEM_CDI = 42,
  RC_SYSTEM_3DO = 43,
  RC_SYSTEM_COLECOVISION = 44,
  RC_SYSTEM_INTELLIVISION = 45,
  RC_SYSTEM_VECTREX = 46,
  RC_SYSTEM_PC8800 = 47,
  RC_SYSTEM_PC9800 = 48,
  RC_SYSTEM_PCFX = 49,
  RC_SYSTEM_ATARI_5200 = 50,
  RC_SYSTEM_ATARI_7800 = 51,
  RC_SYSTEM_X68K = 52,
  RC_SYSTEM_WONDERSWAN = 53,
  RC_SYSTEM_CASSETTEVISION = 54,
  RC_SYSTEM_SUPER_CASSETTEVISION = 55,
  RC_SYSTEM_NEO_GEO_CD = 56,
  RC_SYSTEM_FAIRCHILD_CHANNEL_F = 57,
  RC_SYSTEM_FM_TOWNS = 58,
  RC_SYSTEM_ZX_SPECTRUM = 59,
  RC_SYSTEM_GAME_AND_WATCH = 60,
  RC_SYSTEM_NOKIA_NGAGE = 61,
  RC_SYSTEM_NINTENDO_3DS = 62,
  RC_SYSTEM_SUPERVISION = 63,
  RC_SYSTEM_SHARPX1 = 64,
  RC_SYSTEM_TIC80 = 65,
  RC_SYSTEM_THOMSONTO8 = 66,
  RC_SYSTEM_PC6000 = 67,
  RC_SYSTEM_PICO = 68,
  RC_SYSTEM_MEGADUCK = 69,
  RC_SYSTEM_ZEEBO = 70,
  RC_SYSTEM_ARDUBOY = 71,
  RC_SYSTEM_WASM4 = 72,
  RC_SYSTEM_ARCADIA_2001 = 73,
  RC_SYSTEM_INTERTON_VC_4000 = 74,
  RC_SYSTEM_ELEKTOR_TV_GAMES_COMPUTER = 75,
  RC_SYSTEM_PC_ENGINE_CD = 76,
  RC_SYSTEM_ATARI_JAGUAR_CD = 77,
  RC_SYSTEM_NINTENDO_DSI = 78,
  RC_SYSTEM_TI83 = 79,
  RC_SYSTEM_UZEBOX = 80,
  RC_SYSTEM_FAMICOM_DISK_SYSTEM = 81,
  RC_SYSTEM_PLAYSTATION_3 = 82,

  RC_SYSTEM_HUBS = 100,
  RC_SYSTEM_EVENTS = 101,
  RC_SYSTEM_STANDALONE = 102
};

RC_EXPORT const char* RC_CCONV rc_system_name(uint32_t system_id);

/*****************************************************************************\
| Memory mapping                                                              |
\*****************************************************************************/

enum {
  RC_MEMORY_TYPE_SYSTEM_RAM,          /* normal system memory */
  RC_MEMORY_TYPE_SAVE_RAM,            /* memory that persists between sessions */
  RC_MEMORY_TYPE_VIDEO_RAM,           /* memory reserved for graphical processing */
  RC_MEMORY_TYPE_READONLY,            /* memory that maps to read only data */
  RC_MEMORY_TYPE_HARDWARE_CONTROLLER, /* memory for interacting with system components */
  RC_MEMORY_TYPE_VIRTUAL_RAM,         /* secondary address space that maps to real memory in system RAM */
  RC_MEMORY_TYPE_UNUSED               /* these addresses don't really exist */
};

typedef struct rc_memory_region_t {
  uint32_t start_address;             /* first address of block as queried by RetroAchievements */
  uint32_t end_address;               /* last address of block as queried by RetroAchievements */
  uint32_t real_address;              /* real address for first address of block */
  uint8_t type;                       /* RC_MEMORY_TYPE_ for block */
  const char* description;            /* short description of block */
}
rc_memory_region_t;

typedef struct rc_memory_regions_t {
  const rc_memory_region_t* region;
  uint32_t num_regions;
}
rc_memory_regions_t;

RC_EXPORT const rc_memory_regions_t* RC_CCONV rc_system_memory_regions(uint32_t system_id);

RC_END_C_DECLS

#endif /* RC_SYSTEMS_H */
