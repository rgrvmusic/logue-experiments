/* Generated from installed Logue mkII unit headers. */
#ifndef UNIT_PARAMS_H
#define UNIT_PARAMS_H
#include <stdint.h>
struct UnitParamNames { const char *unit; const char * const *names; uint8_t count; };
static const char * const up_0[] = {"LP CUT", "HP CUT", "RESO", "BRIGHT"};
static const char * const up_1[] = {"TYPE", "DEPTH"};
static const char * const up_2[] = {"AMOUNT", "THRESHOLD"};
static const char * const up_3[] = {"DRIVE", "SHAPE"};
static const char * const up_4[] = {"FREQUENCY", "RESONANCE", "AMOUNT", "WAVE", "DECAY", "MODE"};
static const char * const up_5[] = {"DRIVE", "SHAPE", "FREQ", "RESO", "AMOUNT", "WAVE", "DECAY", "MODE", "COMP", "THRESH"};
static const char * const up_6[] = {"DRIVE", "MIX"};
static const char * const up_7[] = {"CUTOFF", "RESO", "TYPE", "DRIVE", "MIX"};
static const char * const up_8[] = {"AMOUNT", "THRESHOLD"};
static const char * const up_9[] = {"DRIVE", "SHAPE"};
static const char * const up_10[] = {"FREQUENCY", "RESONANCE", "AMOUNT", "WAVE", "DECAY", "MODE"};
static const char * const up_11[] = {"DRIVE", "SHAPE", "FREQ", "RESO", "AMOUNT", "WAVE", "DECAY", "MODE", "COMP", "THRESH"};
static const char * const up_12[] = {"CUTOFF", "DRIVE", "RES", "LOW", "MID", "HIGH", "MIX"};
static const char * const up_13[] = {"TIME", "FDBK", "MIX"};
static const char * const up_14[] = {"CUTOFF", "DRIVE", "RES", "LOW", "MID", "HIGH", "MIX"};
static const char * const up_15[] = {"LOW", "HIGH", "MID"};
static const char * const up_16[] = {"CUTOFF", "RES"};
static const char * const up_17[] = {"SIZE", "DAMP", "MIX"};
static const char * const up_18[] = {"CUTOFF", "RES", "DRIVE", "MODE"};
static const char * const up_19[] = {"CUTOFF", "RESO", "MODE", "BRIGHT"};
static const char * const up_20[] = {"TIME", "MIX"};
static const UnitParamNames g_unit_params[] = {
{"700R", up_0, 4},
{"AMIGA", up_1, 2},
{"Acid Comp", up_2, 2},
{"Acid Distort", up_3, 2},
{"Acid Filter", up_4, 6},
{"AcidFX", up_5, 10},
{"DISTORT", up_6, 2},
{"E2 Filters", up_7, 5},
{"RB COMP", up_8, 2},
{"RB DIST", up_9, 2},
{"RB PCF", up_10, 6},
{"RBX", up_11, 10},
{"RFX", up_12, 7},
{"RFX DLY", up_13, 3},
{"RFX DRIVE", up_14, 7},
{"RFX EQ", up_15, 3},
{"RFX FILT", up_16, 2},
{"RFX REV", up_17, 3},
{"RG20", up_18, 4},
{"RG700S", up_19, 4},
{"TSTRCH", up_20, 2}
};
#define UNIT_PARAM_NAMES_COUNT (sizeof(g_unit_params)/sizeof(g_unit_params[0]))
#endif
