/* Generated from installed Logue mkII unit headers. */
#ifndef UNIT_PARAMS_H
#define UNIT_PARAMS_H
#include <stdint.h>
#include <string.h>
struct UnitParamNames { const char *unit; const char * const *names; uint8_t count; };
static const char * const up_0[] = {"K1", "K2", "K3", "K4", "PATCH", "WAVE", "TYPE", "SUPER", "DETUNE", "LEVEL"};
static const char * const up_1[] = {"BIRDS", "SIZE", "TIMBRE", "PHRASE", "AIR", "SPREAD"};
static const char * const up_2[] = {"VIBRATO", "FLUTTER", "DIMO", "DIMO FRQ"};
static const char * const up_3[] = {"FROGS", "SIZE", "TIMBRE", "PHRASE", "AIR", "SPREAD"};
static const char * const up_4[] = {"BD LVL", "SD LVL", "LOW LVL", "MID LVL", "HI LVL", "MID FRQ", "HI FRQ", "DRIVE"};
static const char * const up_5[] = {"Speed", "Tone"};
static const char * const up_6[] = {"BD LEVEL", "SD LEVEL", "CH LEVEL", "OH LEVEL", "CP LEVEL", "TM LEVEL", "MAP"};
static const char * const up_7[] = {"DECAY", "", "POLY", "BRIGHT", "VEL SENS", "VOLUME", "LFO RATE", "LFO DPTH"};
static const char * const up_8[] = {"BD LEVEL", "SD LEVEL", "CH LEVEL", "OH LEVEL", "CP LEVEL", "TM LEVEL"};
static const char * const up_9[] = {"BD LEVEL", "SD LEVEL", "CH LEVEL", "OH LEVEL", "CP LEVEL", "TM LEVEL", "MAP"};
static const char * const up_10[] = {"MAP", "BD LVL", "SD LVL", "CH LVL", "OH LVL", "BD TUNE", "SD SNAP", "MASTER"};
static const char * const up_11[] = {"BD LVL", "SD LVL"};
static const char * const up_12[] = {"MAP", "BD LVL", "SD LVL"};
static const char * const up_13[] = {"CUTOFF", "RESONANCE", "WAVE", "TUNE", "ENV MOD", "DECAY", "ACCENT", "SLIDE"};
static const char * const up_14[] = {"SAW", "SQUARE", "TRIANGLE", "SUB", "PW", "PWM", "LFO RATE", "LFO PITCH", "GLIDE", "VCA MODE"};
static const char * const up_15[] = {"BD LEVEL", "SD LEVEL", "MAP"};
static const char * const up_16[] = {"PRESET", "", "POLY"};
static const char * const up_17[] = {"VCO1 WV", "VCO2 WV", "VCO3 WV", "EG INT", "ATTACK", "DEC/REL", "SUSTAIN", "VOLUME"};
static const char * const up_18[] = {"VCO1 WV", "VCO2 WV", "VCO3 WV", "EG INT", "ATTACK", "DEC/REL", "SUSTAIN", "VOICE MD"};
static const char * const up_19[] = {"PATCH", "FEEDBACK", "LFO SPD", "LFO DLY", "LFO PIT", "LFO AMP"};
static const char * const up_20[] = {"RAIN", "DIST"};
static const char * const up_21[] = {"SHPE", "SUB", "WAVE A", "WAVE B", "SUB WAVE", "RING MIX", "BIT CRUSH", "DRIFT"};
static const char * const up_22[] = {"LP CUT", "HP CUT", "RESONANCE", "BRIGHT"};
static const char * const up_23[] = {"AMOUNT", "THRESHOLD"};
static const char * const up_24[] = {"DRIVE", "SHAPE"};
static const char * const up_25[] = {"FREQUENCY", "RESONANCE", "AMOUNT", "WAVE", "DECAY", "MODE"};
static const char * const up_26[] = {"DRIVE", "SHAPE", "FREQ", "RESONANCE", "AMOUNT", "WAVE", "DECAY", "MODE", "COMP", "THRESH"};
static const char * const up_27[] = {"TYPE", "DEPTH"};
static const char * const up_28[] = {"DRIVE", "MIX"};
static const char * const up_29[] = {"CUTOFF", "RESONANCE", "TYPE", "DRIVE", "MIX"};
static const char * const up_30[] = {"AMOUNT", "THRESHOLD"};
static const char * const up_31[] = {"DRIVE", "SHAPE"};
static const char * const up_32[] = {"FREQUENCY", "RESONANCE", "AMOUNT", "WAVE", "DECAY", "MODE"};
static const char * const up_33[] = {"DRIVE", "SHAPE", "FREQ", "RESONANCE", "AMOUNT", "WAVE", "DECAY", "MODE", "COMP", "THRESH"};
static const char * const up_34[] = {"CUTOFF", "DRIVE", "RES", "LOW", "MID", "HIGH", "MIX"};
static const char * const up_35[] = {"TIME", "FDBK", "MIX"};
static const char * const up_36[] = {"CUTOFF", "DRIVE", "RES", "LOW", "MID", "HIGH", "MIX"};
static const char * const up_37[] = {"LOW", "HIGH", "MID"};
static const char * const up_38[] = {"CUTOFF", "RES"};
static const char * const up_39[] = {"SIZE", "DAMP", "MIX"};
static const char * const up_40[] = {"CUTOFF", "RES", "DRIVE", "MODE"};
static const char * const up_41[] = {"CUTOFF", "RESONANCE", "MODE", "BRIGHT"};
static const char * const up_42[] = {"TIME", "MIX"};
static const UnitParamNames g_osc_params[] = {
{"BG-1 VA", up_0, 10},
{"Birds", up_1, 6},
{"DIZI", up_2, 4},
{"Frogs", up_3, 6},
{"Hakkuh", up_4, 8},
{"Morsen", up_5, 2},
{"NT-78", up_6, 7},
{"R1 Piano", up_7, 8},
{"RD1", up_8, 6},
{"RD1", up_9, 7},
{"RD404", up_10, 8},
{"RDAHX", up_11, 2},
{"RDAHX", up_12, 3},
{"RG-303", up_13, 8},
{"RG101", up_14, 10},
{"RG909", up_15, 3},
{"RS1", up_16, 3},
{"RVBass", up_17, 8},
{"RVKeys", up_18, 8},
{"RX7", up_19, 6},
{"Storm", up_20, 2},
{"WAVES", up_21, 8},
};
#define OSC_PARAM_NAMES_COUNT (sizeof(g_osc_params)/sizeof(g_osc_params[0]))
static const UnitParamNames g_unit_params[] = {
{"700R", up_22, 4},
{"Acid Comp", up_23, 2},
{"Acid Distort", up_24, 2},
{"Acid Filter", up_25, 6},
{"AcidFX", up_26, 10},
{"AMIGA", up_27, 2},
{"DISTORT", up_28, 2},
{"E2 Filters", up_29, 5},
{"RB COMP", up_30, 2},
{"RB DIST", up_31, 2},
{"RB PCF", up_32, 6},
{"RBX", up_33, 10},
{"RFX", up_34, 7},
{"RFX DLY", up_35, 3},
{"RFX DRIVE", up_36, 7},
{"RFX EQ", up_37, 3},
{"RFX FILT", up_38, 2},
{"RFX REV", up_39, 3},
{"RG20", up_40, 4},
{"RG700S", up_41, 4},
{"TSTRCH", up_42, 2},
};
#define UNIT_PARAM_NAMES_COUNT (sizeof(g_unit_params)/sizeof(g_unit_params[0]))
static inline const UnitParamNames *unit_param_lookup(const UnitParamNames *table, size_t n, const char *unit, uint8_t count) {
  const UnitParamNames *fallback = nullptr;
  for (size_t i = 0; i < n; i++) {
    if (strcmp(table[i].unit, unit) != 0) continue;
    if (table[i].count == count) return &table[i];
    if (!fallback) fallback = &table[i];
  }
  return fallback;
}
#endif
