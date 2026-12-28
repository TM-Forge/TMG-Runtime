/* SPDX-License-Identifier: GPL-3.0-or-later
 * TMR native runtime — TSLB bytecode format and opcode definitions.
 * Copyright (C) 2026 Time And Time Studio
 */
#ifndef TMR_TSLB_H
#define TMR_TSLB_H

#include <stdint.h>

#define TSLB_MAGIC "TSLB"
#define TSLB_FORMAT_VER 1u
#define TSLB_API_VER 1u
#define TSLB_HEADER_SIZE 16u
#define TSLB_SECTION_ENTRY_SIZE 16u
#define TSLB_FUNCTION_SIZE 32u
#define TSLB_ASSET_SIZE 16u
#define TSLB_MAX_SECTIONS 32u
#define TSLB_MAX_FUNCTIONS 4096u
#define TSLB_MAX_CONSTANTS 65536u
#define TSLB_MAX_STRINGS 65536u

typedef struct {
  uint8_t magic[4];
  uint16_t format_ver;
  uint16_t api_ver;
  uint32_t section_count;
  uint32_t file_size;
} tslb_header;

typedef struct {
  uint32_t id;
  uint32_t offset;
  uint32_t size;
  uint32_t count;
} tslb_section;

typedef struct {
  uint32_t name_str;
  uint32_t module_idx;
  uint32_t flags;
  uint32_t arity;
  uint32_t num_slots;
  uint32_t code_offset;
  uint32_t code_count;
  uint32_t line_start;
} tslb_function;

typedef struct {
  uint32_t path_str;
  uint32_t type;
  uint32_t flags;
  uint32_t reserved;
} tslb_asset;

enum {
  TSLB_SEC_STRINGS = 1,
  TSLB_SEC_CONSTANTS = 2,
  TSLB_SEC_FUNCTIONS = 3,
  TSLB_SEC_MODULES = 4,
  TSLB_SEC_ASSET_REFS = 5,
  TSLB_SEC_LINES = 6
};

enum {
  TSLB_FUNC_PUBLIC = 1u,
  TSLB_FUNC_COROUTINE = 2u,
  TSLB_FUNC_SCRIPT = 4u,
  TSLB_FUNC_TASK = 8u
};

enum {
  TSLB_ASSET_PNG = 1,
  TSLB_ASSET_WAV = 2,
  TSLB_ASSET_FONT = 3
};

enum {
  OP_NOP = 0,
  OP_LOADK = 1,
  OP_LOAD_NULL = 2,
  OP_LOAD_TRUE = 3,
  OP_LOAD_FALSE = 4,
  OP_MOVE = 5,
  OP_GET_ENV = 6,
  OP_SET_ENV = 7,
  OP_LOAD_PUBLIC = 8,
  OP_CLOSURE = 9,
  OP_JMP = 10,
  OP_JMP_FALSE = 11,
  OP_JMP_TRUE = 12,
  OP_CALL = 13,
  OP_RETURN = 14,
  OP_RETURN_NULL = 15,
  OP_BUILTIN = 16,
  OP_ENGINE = 17,
  OP_ENGINE_GET = 18,
  OP_ENGINE_SET = 19,
  OP_ADD = 20,
  OP_SUB = 21,
  OP_MUL = 22,
  OP_DIV = 23,
  OP_MOD = 24,
  OP_EQ = 25,
  OP_NEQ = 26,
  OP_LT = 27,
  OP_LE = 28,
  OP_GT = 29,
  OP_GE = 30,
  OP_NOT = 31,
  OP_GET_PROP = 32,
  OP_SET_PROP = 33,
  OP_NEW_ARRAY = 34,
  OP_NEW_OBJECT = 35,
  OP_MAKE_ITER = 36,
  OP_ITER_NEXT = 37,
  OP_WAIT = 38,
  OP_MAX
};

enum {
  BI_PRINT = 0,
  BI_APPEND = 1,
  BI_CREATE_THREAD = 2,
  BI_SEND = 3,
  BI_LIST_THREADS = 4,
  BI_STOP_THREAD = 5,
  BI_ABS = 6,
  BI_SQRT = 7,
  BI_POW = 8,
  BI_FLOOR = 9,
  BI_CEIL = 10,
  BI_ROUND = 11,
  BI_MIN = 12,
  BI_MAX = 13,
  BI_SIN = 14,
  BI_COS = 15,
  BI_TAN = 16,
  BI_LOG = 17,
  BI_EXP = 18,
  BI_RANDOM = 19
};

enum {
  EI_RECT = 0,
  EI_IMAGE = 1,
  EI_GET_CANVAS_SIZE = 2,
  EI_KEY = 3,
  EI_TEXT = 4,
  EI_TEXT_WIDTH = 5,
  EI_SET_GAME = 6,
  EI_FPS = 7,
  EI_REQUEST_FULLSCREEN = 8,
  EI_EXIT_FULLSCREEN = 9,
  EI_SET_FULLSCREEN_CALLBACK = 10,
  EI_HAS_TAB_SWITCHED = 11,
  EI_PRELOAD = 12,
  EI_CHECKPRELOAD = 13,
  EI_PRELOADFAILED = 14,
  EI_UNLOAD = 15,
  EI_AUDIO_PLAY = 16,
  EI_AUDIO_STOP = 17,
  EI_AUDIO_PAUSE = 18,
  EI_AUDIO_RESUME = 19,
  EI_MOUSE_DOWN = 20,
  EI_TOUCH_DOWN = 21,
  EI_TOUCH_X = 22,
  EI_TOUCH_Y = 23,
  EI_HITBOX = 24,
  EI_CHECKHIT = 25,
  EI_SETUP_INFO = 26,
  EI_SETUP_BROWSE_FOLDER = 27,
  EI_SETUP_INSTALL_START = 28,
  EI_SETUP_INSTALL_STEP = 29,
  EI_SETUP_LAUNCH = 30,
  EI_SETUP_OPEN_FOLDER = 31,
  EI_SETUP_QUIT = 32,
  EI_SETUP_WINDOW = 33,
  EI_SETUP_TEXT_INPUT = 34,
  EI_SETUP_UNINSTALL = 35
};

enum {
  EP_AUDIO_VOLUME = 0,
  EP_AUDIO_SFX_VOLUME = 1,
  EP_AUDIO_BGM_VOLUME = 2,
  EP_AUDIO_MUTED_SFX = 3,
  EP_AUDIO_MUTED_BGM = 4,
  EP_MOUSE_X = 5,
  EP_MOUSE_Y = 6
};

#define OP_OP(i) ((uint8_t)((i) & 0xffu))
#define OP_A(i) ((uint8_t)(((i) >> 8) & 0xffu))
#define OP_B(i) ((uint8_t)(((i) >> 16) & 0xffu))
#define OP_C(i) ((uint8_t)(((i) >> 24) & 0xffu))
#define OP_BX(i) ((uint16_t)(((i) >> 16) & 0xffffu))

#endif
