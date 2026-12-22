#include "sound/equalizer_file.h"

#include "core/hash.h"
#include "core/resident.h"

enum {
    VERSION = 3,
    VERSION_2 = 2,
    LEGACY_BANDS = 7,
    LEGACY_NAME_LENGTH = 14,
    LEGACY_NAME = 16,
    LEGACY_CHECKSUM = LEGACY_NAME + EQUALIZER_PRESET_NAME_CAPACITY,
    VERSION_1 = 1,
    VERSION_1_SIZE = 20,
    MAGIC_SIZE = 4,
    VERSION_FIELD = 4,
    PRESET_FIELD = 6,
    GAINS_FIELD = 7,
    NAME_LENGTH_FIELD = 17,
    NAME_FIELD = 20,
    CHECKSUM_FIELD = NAME_FIELD + EQUALIZER_PRESET_NAME_CAPACITY,
    VERSION_1_CHECKSUM_FIELD = 16,
    GAIN_OFFSET = -EQUALIZER_GAIN_MIN_DB,
    GAIN_STEPS = EQUALIZER_GAIN_MAX_DB - EQUALIZER_GAIN_MIN_DB,
    BITS_PER_BYTE = 8
};

static const uint8_t MAGIC[MAGIC_SIZE] = {'E', 'M', 'E', 'Q'};

EqualizerChoice equalizer_file_defaults(void)
{
    return (EqualizerChoice){.preset = EQUALIZER_PRESET_OFF};
}

static uint32_t checksum_of(const uint8_t *bytes, uint32_t field)
{
    return hash_update(HASH_START, bytes, field);
}

void equalizer_file_encode(const EqualizerChoice *choice, uint8_t *bytes)
{
    for (int index = 0; index < EQUALIZER_FILE_SIZE; index++) {
        bytes[index] = index < MAGIC_SIZE ? MAGIC[index] : 0;
    }
    bytes[VERSION_FIELD] = VERSION;
    bytes[PRESET_FIELD] = (uint8_t)choice->preset;
    for (int band = 0; band < EQUALIZER_CUSTOM_BANDS; band++) {
        bytes[GAINS_FIELD + band] = (uint8_t)(choice->custom_gains[band] + GAIN_OFFSET);
    }
    uint32_t length = 0;
    while (length + 1 < EQUALIZER_PRESET_NAME_CAPACITY && choice->preset_name[length] != '\0') {
        length++;
    }
    bytes[NAME_LENGTH_FIELD] = (uint8_t)length;
    for (uint32_t index = 0; index < length; index++) {
        bytes[NAME_FIELD + index] = (uint8_t)choice->preset_name[index];
    }
    uint32_t checksum = checksum_of(bytes, CHECKSUM_FIELD);
    for (int index = 0; index < 4; index++) {
        bytes[CHECKSUM_FIELD + index] = (uint8_t)(checksum >> (BITS_PER_BYTE * index));
    }
}

ECHO_STARTUP_HELPER static bool magic_valid(const uint8_t *bytes)
{
    for (int index = 0; index < MAGIC_SIZE; index++) {
        if (bytes[index] != MAGIC[index]) {
            return false;
        }
    }
    return true;
}

ECHO_STARTUP_HELPER static bool header_valid(const uint8_t *bytes, uint32_t checksum_field,
                                             uint8_t version)
{
    uint32_t checksum = 0;
    for (int index = 3; index >= 0; index--) {
        checksum = checksum << BITS_PER_BYTE | bytes[checksum_field + (uint32_t)index];
    }
    return magic_valid(bytes) && bytes[VERSION_FIELD] == version &&
           checksum == checksum_of(bytes, checksum_field);
}

// Keep each old boost once, at the nearest octave. New bands start flat.
static const uint8_t LEGACY_DESTINATION[LEGACY_BANDS] = {1, 2, 4, 5, 6, 8, 9};

_Static_assert(CHECKSUM_FIELD + 4 == EQUALIZER_FILE_SIZE, "EQ record size");
_Static_assert(GAINS_FIELD + EQUALIZER_CUSTOM_BANDS <= NAME_LENGTH_FIELD, "EQ gain overlap");

ECHO_STARTUP_CODE bool equalizer_file_decode(const uint8_t *bytes, uint32_t length, EqualizerChoice *choice)
{
    if (length < VERSION_1_SIZE || !magic_valid(bytes)) {
        return false;
    }
    uint8_t version = bytes[VERSION_FIELD];
    if (version != VERSION_1 && version != VERSION_2 && version != VERSION) {
        return false;
    }
    bool legacy = version != VERSION;
    uint32_t field = version == VERSION_1 ? VERSION_1_CHECKSUM_FIELD
                                          : legacy ? LEGACY_CHECKSUM : CHECKSUM_FIELD;
    if (length < field + 4 || !header_valid(bytes, field, version) ||
        bytes[PRESET_FIELD] >= EQUALIZER_PRESET_COUNT) {
        return false;
    }
    uint32_t name_length = version == VERSION_1 ? 0 : bytes[legacy ? LEGACY_NAME_LENGTH : NAME_LENGTH_FIELD];
    if (name_length >= EQUALIZER_PRESET_NAME_CAPACITY) {
        return false;
    }
    int count = legacy ? LEGACY_BANDS : EQUALIZER_CUSTOM_BANDS;
    for (int band = 0; band < count; band++) {
        if (bytes[GAINS_FIELD + band] > GAIN_STEPS) {
            return false;
        }
    }
    *choice = equalizer_file_defaults();
    choice->preset = (EqualizerPreset)bytes[PRESET_FIELD];
    for (int band = 0; band < count; band++) {
        int destination = legacy ? LEGACY_DESTINATION[band] : band;
        choice->custom_gains[destination] = (int8_t)(bytes[GAINS_FIELD + band] - GAIN_OFFSET);
    }
    uint32_t start = legacy ? LEGACY_NAME : NAME_FIELD;
    for (uint32_t index = 0; index < name_length; index++) {
        choice->preset_name[index] = (char)bytes[start + index];
    }
    return true;
}

EqualizerCurve equalizer_file_curve(const EqualizerChoice *choice)
{
    if (choice->preset == EQUALIZER_PRESET_FILE) {
        return (EqualizerCurve){0};
    }
    return equalizer_presets_curve(choice->preset, choice->custom_gains);
}
