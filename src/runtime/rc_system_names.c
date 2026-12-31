#include "rc_systems.h"

const char* rc_system_name(uint32_t system_id)
{
  switch (system_id)
  {
    case RC_SYSTEM_3DO:
      return "3DO";

    case RC_SYSTEM_AMIGA:
      return "Amiga";

    case RC_SYSTEM_AMSTRAD_PC:
      return "Amstrad CPC";

    case RC_SYSTEM_APPLE_II:
      return "Apple II";

    case RC_SYSTEM_ARCADE:
      return "Arcade";

    case RC_SYSTEM_ARCADIA_2001:
      return "Arcadia 2001";

    case RC_SYSTEM_ARDUBOY:
      return "Arduboy";

    case RC_SYSTEM_ATARI_2600:
      return "Atari 2600";

    case RC_SYSTEM_ATARI_5200:
      return "Atari 5200";

    case RC_SYSTEM_ATARI_7800:
      return "Atari 7800";

    case RC_SYSTEM_ATARI_JAGUAR:
      return "Atari Jaguar";

    case RC_SYSTEM_ATARI_JAGUAR_CD:
      return "Atari Jaguar CD";

    case RC_SYSTEM_ATARI_LYNX:
      return "Atari Lynx";

    case RC_SYSTEM_ATARI_ST:
      return "Atari ST";

    case RC_SYSTEM_CASSETTEVISION:
      return "CassetteVision";

    case RC_SYSTEM_CDI:
      return "CD-I";

    case RC_SYSTEM_COLECOVISION:
      return "ColecoVision";

    case RC_SYSTEM_COMMODORE_64:
      return "Commodore 64";

    case RC_SYSTEM_DREAMCAST:
      return "Dreamcast";

    case RC_SYSTEM_ELEKTOR_TV_GAMES_COMPUTER:
      return "Elektor TV Games Computer";

    case RC_SYSTEM_EVENTS:
      return "Events";

    case RC_SYSTEM_FAIRCHILD_CHANNEL_F:
      return "Fairchild Channel F";

    case RC_SYSTEM_FAMICOM_DISK_SYSTEM:
      return "Famicom Disk System";

    case RC_SYSTEM_FM_TOWNS:
      return "FM Towns";

    case RC_SYSTEM_GAME_AND_WATCH:
      return "Game & Watch";

    case RC_SYSTEM_GAMEBOY:
      return "GameBoy";

    case RC_SYSTEM_GAMEBOY_ADVANCE:
      return "GameBoy Advance";

    case RC_SYSTEM_GAMEBOY_COLOR:
      return "GameBoy Color";

    case RC_SYSTEM_GAMECUBE:
      return "GameCube";

    case RC_SYSTEM_GAME_GEAR:
      return "Game Gear";

    case RC_SYSTEM_HUBS:
      return "Hubs";

    case RC_SYSTEM_INTELLIVISION:
      return "Intellivision";

    case RC_SYSTEM_INTERTON_VC_4000:
      return "Interton VC 4000";

    case RC_SYSTEM_MAGNAVOX_ODYSSEY2:
      return "Magnavox Odyssey 2";

    case RC_SYSTEM_MASTER_SYSTEM:
      return "Master System";

    case RC_SYSTEM_MEGA_DRIVE:
      return "Sega Genesis";

    case RC_SYSTEM_MEGADUCK:
      return "Mega Duck";

    case RC_SYSTEM_MS_DOS:
      return "MS-DOS";

    case RC_SYSTEM_MSX:
      return "MSX";

    case RC_SYSTEM_NEO_GEO_CD:
      return "Neo Geo CD";

    case RC_SYSTEM_NEOGEO_POCKET:
      return "Neo Geo Pocket";

    case RC_SYSTEM_NINTENDO:
      return "Nintendo Entertainment System";

    case RC_SYSTEM_NINTENDO_64:
      return "Nintendo 64";

    case RC_SYSTEM_NINTENDO_DS:
      return "Nintendo DS";

    case RC_SYSTEM_NINTENDO_DSI:
      return "Nintendo DSi";

    case RC_SYSTEM_NINTENDO_3DS:
      return "Nintendo 3DS";

    case RC_SYSTEM_NOKIA_NGAGE:
      return "Nokia N-Gage";

    case RC_SYSTEM_ORIC:
      return "Oric";

    case RC_SYSTEM_PC6000:
      return "PC-6000";

    case RC_SYSTEM_PC8800:
      return "PC-8000/8800";

    case RC_SYSTEM_PC9800:
      return "PC-9800";

    case RC_SYSTEM_PCFX:
      return "PC-FX";

    case RC_SYSTEM_PC_ENGINE:
      return "PC Engine";

    case RC_SYSTEM_PC_ENGINE_CD:
      return "PC Engine CD";

    case RC_SYSTEM_PLAYSTATION:
      return "PlayStation";

    case RC_SYSTEM_PLAYSTATION_2:
      return "PlayStation 2";

    case RC_SYSTEM_PLAYSTATION_3:
      return "PlayStation 3";

    case RC_SYSTEM_PSP:
      return "PlayStation Portable";

    case RC_SYSTEM_POKEMON_MINI:
      return "Pokemon Mini";

    case RC_SYSTEM_SEGA_32X:
      return "Sega 32X";

    case RC_SYSTEM_SEGA_CD:
      return "Sega CD";
	  
    case RC_SYSTEM_PICO:
      return "Sega Pico";

    case RC_SYSTEM_SATURN:
      return "Sega Saturn";

    case RC_SYSTEM_SG1000:
      return "SG-1000";

    case RC_SYSTEM_SHARPX1:
      return "Sharp X1";

    case RC_SYSTEM_STANDALONE:
      return "Standalone";

    case RC_SYSTEM_SUPER_NINTENDO:
      return "Super Nintendo Entertainment System";

    case RC_SYSTEM_SUPER_CASSETTEVISION:
      return "Super CassetteVision";

    case RC_SYSTEM_SUPERVISION:
      return "Watara Supervision";

    case RC_SYSTEM_THOMSONTO8:
      return "Thomson TO8";

    case RC_SYSTEM_TI83:
      return "TI-83";

    case RC_SYSTEM_TIC80:
      return "TIC-80";

    case RC_SYSTEM_UZEBOX:
      return "Uzebox";

    case RC_SYSTEM_VECTREX:
      return "Vectrex";

    case RC_SYSTEM_VIC20:
      return "VIC-20";

    case RC_SYSTEM_VIRTUAL_BOY:
      return "Virtual Boy";

    case RC_SYSTEM_WASM4:
      return "WASM-4";

    case RC_SYSTEM_WII:
      return "Wii";

    case RC_SYSTEM_WII_U:
      return "Wii-U";

    case RC_SYSTEM_WONDERSWAN:
      return "WonderSwan";

    case RC_SYSTEM_X68K:
      return "X68K";

    case RC_SYSTEM_XBOX:
      return "XBOX";

    case RC_SYSTEM_ZEEBO:
      return "Zeebo";

    case RC_SYSTEM_ZX81:
      return "ZX-81";

    case RC_SYSTEM_ZX_SPECTRUM:
      return "ZX Spectrum";

    default:
      return "Unknown";
  }
}
