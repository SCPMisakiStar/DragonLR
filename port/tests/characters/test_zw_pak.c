/* Standalone tests for the Z Warriors PAK validator and in-memory writer.
   cc -std=gnu99 -Wall -Wextra -Werror -fsanitize=address,undefined -Iport/include \
      port/tests/characters/test_zw_pak.c port/src/plat_zw_pak.c \
      port/src/plat_pak_inspector.c -o zw_pak_test && ./zw_pak_test */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "plat_zw_pak.h"

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAILED %s:%d: %s\n", __FILE__, __LINE__, #x); return 1; } } while (0)

static void put_le32(unsigned char *p, uint32_t value) {
    p[0] = (unsigned char)value;
    p[1] = (unsigned char)(value >> 8);
    p[2] = (unsigned char)(value >> 16);
    p[3] = (unsigned char)(value >> 24);
}

static void put_le64(unsigned char *p, uint64_t value) {
    put_le32(p, (uint32_t)value);
    put_le32(p + 4u, (uint32_t)(value >> 32));
}

static void put_le_float(unsigned char *p, float value) {
    uint32_t bits;
    memcpy(&bits, &value, sizeof(bits));
    put_le32(p, bits);
}

static void put_le16(unsigned char *p, uint16_t value) {
    p[0] = (unsigned char)value;
    p[1] = (unsigned char)(value >> 8);
}

static size_t make_identity_bpe(const unsigned char *raw, size_t raw_size,
                                unsigned char *packed, size_t capacity) {
    size_t p = 8u, pack_size;
    uint32_t i;
    if (raw == NULL || packed == NULL || raw_size == 0u || raw_size > INT16_MAX) return 0u;
    pack_size = 8u + 130u + 2u + raw_size;
    if (pack_size > capacity) return 0u;
    memset(packed, 0, capacity);
    put_le32(packed, (uint32_t)raw_size);
    put_le32(packed + 4u, (uint32_t)pack_size);
    packed[p++] = 255u; /* skip identity codes 0..127, then define code 128 */
    packed[p++] = 128u;
    packed[p++] = 126u; /* define identity codes 129..255 */
    for (i = 129u; i < 256u; ++i) packed[p++] = (unsigned char)i;
    packed[p++] = (unsigned char)(raw_size >> 8);
    packed[p++] = (unsigned char)raw_size;
    memcpy(packed + p, raw, raw_size);
    return pack_size;
}

static size_t make_pak_with_first_entry(unsigned char *buffer, size_t capacity,
                                        uint32_t count, const unsigned char *entry,
                                        size_t entry_size) {
    size_t header = (4u + 4u * ((size_t)count + 1u) + 0x3fu) & ~(size_t)0x3fu;
    size_t part_size = (entry_size + 0x3fu) & ~(size_t)0x3fu;
    size_t total = header + part_size;
    uint32_t i;
    if (entry == NULL || entry_size == 0u || total > capacity) return 0u;
    memset(buffer, 0, capacity);
    put_le32(buffer, count);
    put_le32(buffer + 4u, (uint32_t)header);
    for (i = 1u; i <= count; ++i) {
        put_le32(buffer + 4u + (size_t)i * 4u, (uint32_t)total);
    }
    memcpy(buffer + header, entry, entry_size);
    return total;
}

static size_t make_pak_with_entry_at(unsigned char *buffer, size_t capacity,
                                          uint32_t count, uint32_t part_index,
                                          const unsigned char *entry, size_t entry_size) {
    size_t header = (4u + 4u * ((size_t)count + 1u) + 0x3fu) & ~(size_t)0x3fu;
    size_t part_size = (entry_size + 0x3fu) & ~(size_t)0x3fu;
    size_t total = header + part_size;
    uint32_t i;
    if (buffer == NULL || entry == NULL || entry_size == 0u ||
        part_index >= count || total > capacity) return 0u;
    memset(buffer, 0, capacity);
    put_le32(buffer, count);
    for (i = 0u; i <= count; ++i)
        put_le32(buffer + 4u + (size_t)i * 4u,
                 (uint32_t)(i <= part_index ? header : total));
    memcpy(buffer + header, entry, entry_size);
    return total;
}

static size_t make_empty_pak(unsigned char *buffer, size_t capacity, uint32_t count) {
    size_t header = (4u + 4u * ((size_t)count + 1u) + 0x3fu) & ~(size_t)0x3fu;
    uint32_t i;
    if (header > capacity) return 0u;
    memset(buffer, 0, capacity);
    put_le32(buffer, count);
    for (i = 0; i <= count; ++i) put_le32(buffer + 4u + (size_t)i * 4u, (uint32_t)header);
    return header;
}

static void make_mesh_header(unsigned char *mesh, size_t size, uint32_t first_record) {
    memset(mesh, 0, size);
    put_le32(mesh, 0x6c646d70u); /* pmdl */
    put_le32(mesh + 0x6cu, first_record);
}

int main(void) {
    PortZwModelPart parts[PORT_ZW_MODEL_PART_COUNT];
    unsigned char metadata[24] = {0};
    unsigned char tiny[3] = {1, 2, 3};
    PortZwPakInfo info;
    PortPakInfo companion_info;
    PortZwAnimPakInfo anim_pak_info;
    unsigned char companion[0x1000];
    unsigned char move_companion[0x1000];
    unsigned char skill_companion[0x1000];
    unsigned char base_effects[0x1000];
    unsigned char skill_effects[0x1000];
    unsigned char tech_effects[0x1000];
    unsigned char tech_fx_override[0x1000];
    unsigned char tech_fx_override_blob[7] = {4u, 3u, 2u, 1u, 8u, 7u, 6u};
    unsigned char base_camera_pack[0x1000], donor_camera_pack[0x1000];
    unsigned char base_common_pack[0x2000], donor_common_pack[0x2000];
    unsigned char camera_base_effects[0x4000], camera_donor_effects[0x4000];
    unsigned char camera_base_blob[4] = {1u, 2u, 3u, 4u};
    unsigned char camera_donor_blob[5] = {9u, 8u, 7u, 6u, 5u};
    unsigned char tint_key[192], tint_inner[0x400], tint_outer[0x1000], tint_common[0x1000];
    PortZwEffectsWarriorSpec tint_spec;
    PortPakInfo tint_info;
    PortPakEntryInfo tint_outer_entry, tint_inner_entry, tint_effect_entry;
    size_t tint_common_offset = 0u;
    void *tinted_pak = NULL;
    size_t tint_inner_size, tint_outer_size, tint_common_size, tinted_pak_size = 0u;
    float tint_rgb[4];
    unsigned char lab_super[0x244] = {0};
    unsigned char lab_super_donor[0x244] = {0};
    unsigned char lab_skill[0xC8] = {0};
    PortZwLabSpec lab_spec, model_lab_spec;
    void *lab_super_out = NULL, *lab_skill_out = NULL;
    void *model_lab_pak = NULL;
    size_t model_lab_pak_size = 0u;
    size_t lab_super_out_size = 0u, lab_skill_out_size = 0u;
    int32_t lab_i32;
    float lab_f32;
    unsigned char anim_raw[0x200];
    unsigned char anim_bpe[0x300];
    static unsigned char anim_scratch[PORT_ZW_ANIM_RAW_MAX_SIZE];
    size_t companion_size;
    size_t anim_bpe_size;
    void *pak = NULL;
    size_t pak_size = 0;
    void *deep_pak = NULL;
    size_t deep_pak_size = 0;
    void *composed_pak = NULL;
    size_t composed_pak_size = 0u;
    uint32_t i;
    unsigned char mesh[0x210u + 0x10u + 3u * PORT_ZW_MODEL_SEAM_VERTEX_STRIDE + PORT_ZW_MODEL_SEAM_TRIANGLE_STRIDE];
    unsigned char deep_mesh[0x90u + 32u * 0x60u];
    PortZwModelInfo model_info;
    PortZwModelVertex decoded_vertex;
    unsigned char texture_table[0x1c0] = {0};
    unsigned char chain_table[PORT_ZW_CHAIN_PARAM_SIZE] = {0};
    uint32_t resolved_entry = 99u;
    PortZwTextureInfo texture_info;
    PortZwChainInfo chain_info;
    void *composed_anim = NULL;
    size_t composed_anim_size = 0u;
    PortZwAnimDonorRange anim_range;
    PortZwAnimWarriorSpec warrior_anim_spec;
    PortZwEffectsWarriorSpec effects_spec;
    PortPakInfo composed_anim_info;
    PortPakEntryInfo source_anim_entry, output_anim_entry;
    PortPakEntryInfo nested_common_entry, nested_camera_entry;
    const unsigned char *nested_common, *nested_camera;
    size_t nested_common_size, nested_camera_size;
    size_t base_effects_size, skill_effects_size, tech_effects_size;
    size_t base_camera_pack_size, donor_camera_pack_size;
    size_t base_common_pack_size, donor_common_pack_size;
    size_t camera_base_effects_size, camera_donor_effects_size;
    void *composed_effects = NULL;
    size_t composed_effects_size = 0u;

    /* Technique and aura colour tinting: float colour keys inside nested effect PAKs. */
    memset(tint_key, 0, sizeof(tint_key));
    for (i = 0u; i < 12u; ++i) {
        float red[4] = {255.0f, 0.0f, 0.0f, 255.0f};
        memcpy(tint_key + (size_t)i * 16u, red, sizeof(red));
    }
    tint_inner_size = make_pak_with_entry_at(tint_inner, sizeof(tint_inner),
                                              1u, 0u, tint_key, sizeof(tint_key));
    CHECK(tint_inner_size != 0u);
    tint_outer_size = make_pak_with_entry_at(tint_outer, sizeof(tint_outer),
                                              5u, 0u, tint_inner, tint_inner_size);
    CHECK(tint_outer_size != 0u);
    memset(&tint_spec, 0, sizeof(tint_spec));
    tint_spec.skill_colour[0] = 0x00FF0000u; /* BGR: pure blue */
    CHECK(PortZwEffects_TintWarriorPak(tint_outer, tint_outer_size, &tint_spec,
                                       &tinted_pak, &tinted_pak_size));
    CHECK(tinted_pak_size == tint_outer_size);
    CHECK(PortPak_InspectMemory(tinted_pak, tinted_pak_size, &tint_info));
    CHECK(PortPak_GetEntry(tinted_pak, tinted_pak_size, &tint_info, 0u, &tint_outer_entry));
    CHECK(PortPak_InspectMemory((unsigned char *)tinted_pak + tint_outer_entry.offset,
                                tint_outer_entry.size, &tint_info));
    CHECK(PortPak_GetEntry((unsigned char *)tinted_pak + tint_outer_entry.offset,
                           tint_outer_entry.size, &tint_info, 0u, &tint_inner_entry));
    memcpy(tint_rgb, (unsigned char *)tinted_pak + tint_outer_entry.offset +
                     tint_inner_entry.offset, sizeof(tint_rgb));
    CHECK(tint_rgb[0] == 0.0f && tint_rgb[1] == 0.0f && tint_rgb[2] == 255.0f);
    free(tinted_pak);
    tinted_pak = NULL;
    tinted_pak_size = 0u;

    /* The full Warrior PAK builder applies the configured tint as its final effects pass. */
    CHECK(PortZwEffects_BuildWarriorPak(tint_outer, tint_outer_size, &tint_spec,
                                        &tinted_pak, &tinted_pak_size, &tint_info));
    CHECK(PortPak_GetEntry(tinted_pak, tinted_pak_size, &tint_info, 0u, &tint_outer_entry));
    CHECK(PortPak_InspectMemory((unsigned char *)tinted_pak + tint_outer_entry.offset,
                                tint_outer_entry.size, &tint_info));
    CHECK(PortPak_GetEntry((unsigned char *)tinted_pak + tint_outer_entry.offset,
                           tint_outer_entry.size, &tint_info, 0u, &tint_inner_entry));
    memcpy(tint_rgb, (unsigned char *)tinted_pak + tint_outer_entry.offset +
                     tint_inner_entry.offset, sizeof(tint_rgb));
    CHECK(tint_rgb[0] == 0.0f && tint_rgb[1] == 0.0f && tint_rgb[2] == 255.0f);
    free(tinted_pak);
    tinted_pak = NULL;
    tinted_pak_size = 0u;

    /* Aura colour recursively tints the effect packs held by common-effects part 5. */
    tint_common_size = make_pak_with_entry_at(tint_common, sizeof(tint_common),
                                               1u, 0u, tint_inner, tint_inner_size);
    CHECK(tint_common_size != 0u);
    tint_outer_size = make_pak_with_entry_at(tint_outer, sizeof(tint_outer),
                                              6u, 5u, tint_common, tint_common_size);
    CHECK(tint_outer_size != 0u);
    memset(&tint_spec, 0, sizeof(tint_spec));
    tint_spec.aura_colour = 0x0000FF00u; /* BGR: pure green */
    CHECK(PortZwEffects_TintWarriorPak(tint_outer, tint_outer_size, &tint_spec,
                                       &tinted_pak, &tinted_pak_size));
    CHECK(PortPak_InspectMemory(tinted_pak, tinted_pak_size, &tint_info));
    CHECK(PortPak_GetEntry(tinted_pak, tinted_pak_size, &tint_info, 5u, &tint_outer_entry));
    tint_common_offset = tint_outer_entry.offset;
    CHECK(PortPak_InspectMemory((unsigned char *)tinted_pak + tint_common_offset,
                                tint_outer_entry.size, &tint_info));
    CHECK(PortPak_GetEntry((unsigned char *)tinted_pak + tint_common_offset,
                           tint_outer_entry.size, &tint_info, 0u, &tint_inner_entry));
    CHECK(PortPak_InspectMemory((unsigned char *)tinted_pak + tint_common_offset +
                                tint_inner_entry.offset, tint_inner_entry.size, &tint_info));
    CHECK(PortPak_GetEntry((unsigned char *)tinted_pak + tint_common_offset +
                           tint_inner_entry.offset, tint_inner_entry.size, &tint_info,
                           0u, &tint_effect_entry));
    memcpy(tint_rgb, (unsigned char *)tinted_pak + tint_common_offset +
                     tint_inner_entry.offset + tint_effect_entry.offset, sizeof(tint_rgb));
    CHECK(tint_rgb[0] == 0.0f && tint_rgb[1] == 255.0f && tint_rgb[2] == 0.0f);
    free(tinted_pak);
    tinted_pak = NULL;
    tinted_pak_size = 0u;

    /* Technique Lab stat patching: model part 23 and Blast 1 part 24. */
    memset(&lab_spec, 0, sizeof(lab_spec));
    lab_i32 = 100;
    memcpy(lab_super + 0x184u, &lab_i32, sizeof(lab_i32));
    lab_i32 = 25;
    memcpy(lab_super + 0x190u, &lab_i32, sizeof(lab_i32));
    lab_f32 = 2.0f;
    memcpy(lab_super + 0x16Cu, &lab_f32, sizeof(lab_f32));
    lab_f32 = 1.0f;
    memcpy(lab_super + 0x178u, &lab_f32, sizeof(lab_f32));
    lab_i32 = 100;
    memcpy(lab_skill + 0x84u, &lab_i32, sizeof(lab_i32));
    lab_i32 = 50;
    memcpy(lab_skill + 0x8Cu, &lab_i32, sizeof(lab_i32));
    lab_spec.set[2] = (1u << 0) | (1u << 2) | (1u << 8) | (1u << 11);
    lab_spec.values[2][0] = 200;
    lab_spec.values[2][2] = 3;
    lab_spec.values[2][8] = 50;
    lab_spec.values[2][11] = 1;
    lab_spec.set[0] = (1u << 0) | (1u << 3) | (1u << 7) |
                      (1u << 11) | (1u << 13) | (1u << 14);
    lab_spec.values[0][0] = 200;
    lab_spec.values[0][3] = 120;
    lab_spec.values[0][7] = 150;
    lab_spec.values[0][11] = 1;
    lab_spec.values[0][13] = 25;
    lab_spec.values[0][14] = 400;
    CHECK(PortZwLab_Apply(lab_super, sizeof(lab_super), lab_skill, sizeof(lab_skill),
                          &lab_spec, &lab_super_out, &lab_super_out_size,
                          &lab_skill_out, &lab_skill_out_size));
    CHECK(lab_super_out_size == sizeof(lab_super) && lab_skill_out_size == sizeof(lab_skill));
    memcpy(&lab_i32, (unsigned char *)lab_super_out + 0x184u, sizeof(lab_i32));
    CHECK(lab_i32 == 200);
    memcpy(&lab_i32, (unsigned char *)lab_super_out + 0x190u, sizeof(lab_i32));
    CHECK(lab_i32 == 50);
    CHECK(((unsigned char *)lab_super_out)[0x9Cu] == 2u);
    memcpy(&lab_f32, (unsigned char *)lab_super_out + 0x16Cu, sizeof(lab_f32));
    CHECK(lab_f32 == 5.0f);
    memcpy(&lab_f32, (unsigned char *)lab_super_out + 0x178u, sizeof(lab_f32));
    CHECK(lab_f32 == 2.5f);
    memcpy(&lab_i32, (unsigned char *)lab_super_out + 0x0Cu, sizeof(lab_i32));
    CHECK((lab_i32 & 1) != 0);
    memcpy(&lab_i32, (unsigned char *)lab_skill_out + 0x84u, sizeof(lab_i32));
    CHECK(lab_i32 == 200);
    memcpy(&lab_i32, (unsigned char *)lab_skill_out + 0x8Cu, sizeof(lab_i32));
    CHECK(lab_i32 == 100);
    CHECK(((unsigned char *)lab_skill_out)[0x96u] == 20u);
    memcpy(&lab_f32, (unsigned char *)lab_skill_out + 0xA0u, sizeof(lab_f32));
    CHECK(lab_f32 == 1.5f);
    memcpy(&lab_i32, (unsigned char *)lab_skill_out + 0xA8u, sizeof(lab_i32));
    CHECK(lab_i32 == 25);
    memcpy(&lab_i32, (unsigned char *)lab_skill_out + 0xB0u, sizeof(lab_i32));
    CHECK(lab_i32 == 400);
    CHECK(memcmp(lab_super, lab_super_out, sizeof(lab_super)) != 0);
    CHECK(memcmp(lab_skill, lab_skill_out, sizeof(lab_skill)) != 0);
    free(lab_super_out);
    free(lab_skill_out);
    lab_super_out = NULL;
    lab_skill_out = NULL;
    lab_spec.set[2] = (1u << 12);
    CHECK(!PortZwLab_Apply(lab_super, sizeof(lab_super), lab_skill, sizeof(lab_skill),
                           &lab_spec, &lab_super_out, &lab_super_out_size,
                           &lab_skill_out, &lab_skill_out_size));
    CHECK(lab_super_out == NULL && lab_skill_out == NULL);

    /* LIKE copies only the source-defined behavior/rules fields from a donor technique column. */
    for (i = 0u; i < sizeof(lab_super_donor); ++i)
        lab_super_donor[i] = (unsigned char)(i * 13u + 7u);
    memset(&lab_spec, 0, sizeof(lab_spec));
    lab_spec.set[2] = (1u << 12);
    lab_spec.like_super[0] = lab_super_donor;
    lab_spec.like_super_size[0] = sizeof(lab_super_donor);
    lab_spec.like_column[0] = 1u;
    CHECK(PortZwLab_Apply(lab_super, sizeof(lab_super), lab_skill, sizeof(lab_skill),
                          &lab_spec, &lab_super_out, &lab_super_out_size,
                          &lab_skill_out, &lab_skill_out_size));
    CHECK(memcmp((unsigned char *)lab_super_out + 0x000u,
                 lab_super_donor + 0x004u, 4u) == 0);
    CHECK(memcmp((unsigned char *)lab_super_out + 0x00Cu,
                 lab_super_donor + 0x010u, 4u) == 0);
    CHECK(((unsigned char *)lab_super_out)[0x13Bu] == lab_super_donor[0x13Cu]);
    CHECK(((unsigned char *)lab_super_out)[0x153u] == lab_super_donor[0x154u]);
    CHECK(((unsigned char *)lab_super_out)[0x156u] == lab_super_donor[0x157u]);
    free(lab_super_out);
    free(lab_skill_out);
    lab_super_out = NULL;
    lab_skill_out = NULL;

    companion_size = make_empty_pak(companion, sizeof(companion), PORT_ZW_ANIM_MIN_PART_COUNT);
    CHECK(companion_size != 0u);
    CHECK(PortZwPak_InspectAnimationFile(companion, companion_size, &companion_info));
    companion_size = make_empty_pak(companion, sizeof(companion), PORT_ZW_ANIM_MIN_PART_COUNT - 1u);
    CHECK(companion_size != 0u);
    CHECK(!PortZwPak_InspectAnimationFile(companion, companion_size, &companion_info));
    companion_size = make_empty_pak(companion, sizeof(companion), PORT_ZW_EFFECT_MIN_PART_COUNT);
    CHECK(companion_size != 0u);
    CHECK(PortZwPak_InspectEffectsFile(companion, companion_size, &companion_info));
    companion_size = make_empty_pak(companion, sizeof(companion), PORT_ZW_EFFECT_MIN_PART_COUNT - 1u);
    CHECK(companion_size != 0u);
    CHECK(!PortZwPak_InspectEffectsFile(companion, companion_size, &companion_info));

    /* Compose two Blast 1 effects and one technique effect into a base pack whose common-effects part is a valid nested PAK. */
    base_common_pack_size = make_empty_pak(base_common_pack, sizeof(base_common_pack), 8u);
    CHECK(base_common_pack_size != 0u);
    CHECK(PortPak_InspectMemory(base_common_pack, base_common_pack_size, &companion_info));
    base_effects_size = make_pak_with_entry_at(base_effects, sizeof(base_effects), 6u,
                                               5u, base_common_pack, base_common_pack_size);
    skill_effects_size = make_pak_with_entry_at(skill_effects, sizeof(skill_effects), 2u,
                                               1u, tiny, sizeof(tiny));
    tech_effects_size = make_pak_with_entry_at(tech_effects, sizeof(tech_effects), 5u,
                                              3u, camera_donor_blob, sizeof(camera_donor_blob));
    CHECK(base_effects_size != 0u && skill_effects_size != 0u && tech_effects_size != 0u);
    memset(&effects_spec, 0, sizeof(effects_spec));
    effects_spec.skill_paks[1] = skill_effects;
    effects_spec.skill_sizes[1] = skill_effects_size;
    effects_spec.skill_from[1] = 1u;
    effects_spec.technique_paks[0] = tech_effects;
    effects_spec.technique_sizes[0] = tech_effects_size;
    effects_spec.technique_from[0] = 1u;
    effects_spec.skill_fx_paks[0] = skill_effects;
    effects_spec.skill_fx_sizes[0] = skill_effects_size;
    effects_spec.skill_fx_from[0] = 1u;
    effects_spec.technique_fx_paks[1] = tech_effects;
    effects_spec.technique_fx_sizes[1] = tech_effects_size;
    effects_spec.technique_fx_from[1] = 1u;
    CHECK(PortZwEffects_BuildWarriorPak(base_effects, base_effects_size, &effects_spec,
                                        &composed_effects, &composed_effects_size,
                                        &companion_info));
    CHECK(composed_effects != NULL && composed_effects_size != 0u);
    /* Base move-set donors populate skill slot 1 and technique slot 0 (destinations 1 and 2). */
    CHECK(PortPak_InspectMemory(skill_effects, skill_effects_size, &composed_anim_info));
    CHECK(PortPak_GetEntry(skill_effects, skill_effects_size, &composed_anim_info,
                           1u, &source_anim_entry));
    CHECK(PortPak_InspectMemory(composed_effects, composed_effects_size, &composed_anim_info));
    CHECK(PortPak_GetEntry(composed_effects, composed_effects_size, &composed_anim_info,
                           1u, &output_anim_entry));
    CHECK(source_anim_entry.size == output_anim_entry.size);
    CHECK(memcmp(skill_effects + source_anim_entry.offset,
                 (const unsigned char *)composed_effects + output_anim_entry.offset,
                 source_anim_entry.size) == 0);
    CHECK(PortPak_InspectMemory(tech_effects, tech_effects_size, &composed_anim_info));
    CHECK(PortPak_GetEntry(tech_effects, tech_effects_size, &composed_anim_info,
                           3u, &source_anim_entry));
    CHECK(PortPak_InspectMemory(composed_effects, composed_effects_size, &composed_anim_info));
    CHECK(PortPak_GetEntry(composed_effects, composed_effects_size, &composed_anim_info,
                           2u, &output_anim_entry));
    CHECK(source_anim_entry.size == output_anim_entry.size);
    CHECK(memcmp(tech_effects + source_anim_entry.offset,
                 (const unsigned char *)composed_effects + output_anim_entry.offset,
                 source_anim_entry.size) == 0);
    CHECK(PortPak_InspectMemory(skill_effects, skill_effects_size, &composed_anim_info));
    CHECK(PortPak_GetEntry(skill_effects, skill_effects_size, &composed_anim_info,
                           1u, &source_anim_entry));
    CHECK(PortPak_InspectMemory(composed_effects, composed_effects_size, &composed_anim_info));
    CHECK(PortPak_GetEntry(composed_effects, composed_effects_size, &composed_anim_info,
                           0u, &output_anim_entry));
    CHECK(source_anim_entry.size == output_anim_entry.size);
    CHECK(memcmp(skill_effects + source_anim_entry.offset,
                 (const unsigned char *)composed_effects + output_anim_entry.offset,
                 source_anim_entry.size) == 0);
    CHECK(PortPak_InspectMemory(tech_effects, tech_effects_size, &composed_anim_info));
    CHECK(PortPak_GetEntry(tech_effects, tech_effects_size, &composed_anim_info,
                           3u, &source_anim_entry));
    CHECK(PortPak_InspectMemory(composed_effects, composed_effects_size, &composed_anim_info));
    CHECK(PortPak_GetEntry(composed_effects, composed_effects_size, &composed_anim_info,
                           3u, &output_anim_entry));
    CHECK(source_anim_entry.size == output_anim_entry.size);
    CHECK(memcmp(tech_effects + source_anim_entry.offset,
                 (const unsigned char *)composed_effects + output_anim_entry.offset,
                 source_anim_entry.size) == 0);
    CHECK(PortPak_InspectMemory(base_effects, base_effects_size, &composed_anim_info));
    CHECK(PortPak_GetEntry(base_effects, base_effects_size, &composed_anim_info,
                           5u, &source_anim_entry));
    CHECK(PortPak_InspectMemory(composed_effects, composed_effects_size, &composed_anim_info));
    CHECK(PortPak_GetEntry(composed_effects, composed_effects_size, &composed_anim_info,
                           5u, &output_anim_entry));
    /* No donor camera table means common-effects part 5 must remain byte-for-byte unchanged. */
    CHECK(source_anim_entry.size == output_anim_entry.size);
    CHECK(memcmp(base_effects + source_anim_entry.offset,
                 (const unsigned char *)composed_effects + output_anim_entry.offset,
                 source_anim_entry.size) == 0);

    /* A second-stage technique FX donor overrides the base move-set donor at the same slot. */
    free(composed_effects);
    composed_effects = NULL;
    composed_effects_size = 0u;
    {
        size_t override_size = make_pak_with_entry_at(tech_fx_override, sizeof(tech_fx_override),
                                                      5u, 3u, tech_fx_override_blob,
                                                      sizeof(tech_fx_override_blob));
        CHECK(override_size != 0u);
        CHECK(PortPak_InspectMemory(tech_fx_override, override_size, &composed_anim_info));
        CHECK(PortPak_GetEntry(tech_fx_override, override_size, &composed_anim_info, 3u, &source_anim_entry));
        effects_spec.technique_fx_paks[0] = tech_fx_override;
        effects_spec.technique_fx_sizes[0] = override_size;
        effects_spec.technique_fx_from[0] = 1u;
        CHECK(PortZwEffects_BuildWarriorPak(base_effects, base_effects_size, &effects_spec,
                                            &composed_effects, &composed_effects_size,
                                            &companion_info));
        CHECK(PortPak_InspectMemory(tech_fx_override, override_size, &composed_anim_info));
        CHECK(PortPak_GetEntry(tech_fx_override, override_size, &composed_anim_info,
                               3u, &source_anim_entry));
    }
    CHECK(PortPak_InspectMemory(composed_effects, composed_effects_size, &composed_anim_info));
    CHECK(PortPak_GetEntry(composed_effects, composed_effects_size, &composed_anim_info,
                           2u, &output_anim_entry));
    CHECK(source_anim_entry.size == output_anim_entry.size);
    CHECK(memcmp(tech_fx_override + source_anim_entry.offset,
                 (const unsigned char *)composed_effects + output_anim_entry.offset,
                 source_anim_entry.size) == 0);
    effects_spec.technique_fx_paks[0] = NULL;
    effects_spec.technique_fx_sizes[0] = 0u;
    effects_spec.technique_fx_from[0] = 0u;
    effects_spec.skill_fx_from[0] = 2u;
    CHECK(!PortZwEffects_BuildWarriorPak(base_effects, base_effects_size, &effects_spec,
                                         &pak, &pak_size, &companion_info));
    CHECK(pak == NULL && pak_size == 0u);
    free(composed_effects);
    composed_effects = NULL;
    composed_effects_size = 0u;

    /* The camera pack is nested in effects part 5 -> common sub-part 7. */
    base_camera_pack_size = make_pak_with_entry_at(base_camera_pack, sizeof(base_camera_pack),
                                                   4u, 0u, camera_base_blob,
                                                   sizeof(camera_base_blob));
    donor_camera_pack_size = make_pak_with_entry_at(donor_camera_pack, sizeof(donor_camera_pack),
                                                    4u, 1u, camera_donor_blob,
                                                    sizeof(camera_donor_blob));
    base_common_pack_size = make_pak_with_entry_at(base_common_pack, sizeof(base_common_pack),
                                                   8u, 7u, base_camera_pack,
                                                   base_camera_pack_size);
    donor_common_pack_size = make_pak_with_entry_at(donor_common_pack, sizeof(donor_common_pack),
                                                    8u, 7u, donor_camera_pack,
                                                    donor_camera_pack_size);
    camera_base_effects_size = make_pak_with_entry_at(camera_base_effects,
                                                      sizeof(camera_base_effects), 7u, 5u,
                                                      base_common_pack, base_common_pack_size);
    camera_donor_effects_size = make_pak_with_entry_at(camera_donor_effects,
                                                       sizeof(camera_donor_effects), 6u, 5u,
                                                       donor_common_pack, donor_common_pack_size);
    CHECK(base_camera_pack_size != 0u && donor_camera_pack_size != 0u);
    CHECK(base_common_pack_size != 0u && donor_common_pack_size != 0u);
    CHECK(camera_base_effects_size != 0u && camera_donor_effects_size != 0u);
    CHECK(PortPak_InspectMemory(camera_donor_effects, camera_donor_effects_size, &composed_anim_info));
    CHECK(PortPak_GetEntry(camera_donor_effects, camera_donor_effects_size, &composed_anim_info,
                           5u, &source_anim_entry));
    nested_common = camera_donor_effects + source_anim_entry.offset;
    nested_common_size = source_anim_entry.size;
    CHECK(PortPak_InspectMemory(nested_common, nested_common_size, &composed_anim_info));
    CHECK(PortPak_GetEntry(nested_common, nested_common_size, &composed_anim_info,
                           7u, &nested_common_entry));
    nested_camera = nested_common + nested_common_entry.offset;
    nested_camera_size = nested_common_entry.size;
    CHECK(PortPak_InspectMemory(nested_camera, nested_camera_size, &composed_anim_info));
    CHECK(PortPak_GetEntry(nested_camera, nested_camera_size, &composed_anim_info,
                           1u, &nested_camera_entry));
    CHECK(nested_camera_entry.size == 0x40u);
    CHECK(nested_camera_entry.size >= sizeof(camera_donor_blob));
    CHECK(memcmp(nested_camera + nested_camera_entry.offset,
                 camera_donor_blob, sizeof(camera_donor_blob)) == 0);
    memset(&effects_spec, 0, sizeof(effects_spec));
    effects_spec.technique_paks[0] = camera_donor_effects;
    effects_spec.technique_sizes[0] = camera_donor_effects_size;
    effects_spec.technique_from[0] = 1u;
    effects_spec.technique_camera_paks[0] = camera_donor_effects;
    effects_spec.technique_camera_sizes[0] = camera_donor_effects_size;
    effects_spec.technique_camera_from[0] = 1u;
    CHECK(effects_spec.technique_camera_sizes[0] == camera_donor_effects_size);
    effects_spec.ultimate_loop_camera_pak = camera_donor_effects;
    effects_spec.ultimate_loop_camera_size = camera_donor_effects_size;
    effects_spec.ultimate_loop_camera_from = 1u;
    CHECK(PortZwEffects_BuildWarriorPak(camera_base_effects, camera_base_effects_size,
                                        &effects_spec, &composed_effects,
                                        &composed_effects_size, &companion_info));
    CHECK(composed_effects != NULL && composed_effects_size != 0u);
    CHECK(PortPak_InspectMemory(composed_effects, composed_effects_size, &composed_anim_info));
    CHECK(PortPak_GetEntry(composed_effects, composed_effects_size, &composed_anim_info,
                           5u, &source_anim_entry));
    nested_common = (const unsigned char *)composed_effects + source_anim_entry.offset;
    nested_common_size = source_anim_entry.size;
    CHECK(PortPak_InspectMemory(nested_common, nested_common_size, &composed_anim_info));
    CHECK(PortPak_GetEntry(nested_common, nested_common_size, &composed_anim_info,
                           7u, &nested_common_entry));
    nested_camera = nested_common + nested_common_entry.offset;
    nested_camera_size = nested_common_entry.size;
    CHECK(PortPak_InspectMemory(nested_camera, nested_camera_size, &composed_anim_info));
    CHECK(PortPak_GetEntry(nested_camera, nested_camera_size, &composed_anim_info,
                           0u, &nested_camera_entry));
    CHECK(nested_camera_entry.size == 0x40u);
    CHECK(memcmp(nested_camera + nested_camera_entry.offset,
                 camera_donor_blob, sizeof(camera_donor_blob)) == 0);
    CHECK(PortPak_GetEntry(nested_camera, nested_camera_size, &composed_anim_info,
                           2u, &nested_camera_entry));
    CHECK(nested_camera_entry.size == 0x40u);
    CHECK(memcmp(nested_camera + nested_camera_entry.offset,
                 camera_donor_blob, sizeof(camera_donor_blob)) == 0);
    free(composed_effects);
    composed_effects = NULL;
    composed_effects_size = 0u;

    /* A rush Ultimate keeps its own loop camera even when cam_ultimate_loop is configured. */
    effects_spec.ultimate_is_rush = 1u;
    CHECK(PortZwEffects_BuildWarriorPak(camera_base_effects, camera_base_effects_size,
                                        &effects_spec, &composed_effects,
                                        &composed_effects_size, &companion_info));
    CHECK(PortPak_InspectMemory(composed_effects, composed_effects_size, &composed_anim_info));
    CHECK(PortPak_GetEntry(composed_effects, composed_effects_size, &composed_anim_info,
                           5u, &source_anim_entry));
    nested_common = (const unsigned char *)composed_effects + source_anim_entry.offset;
    nested_common_size = source_anim_entry.size;
    CHECK(PortPak_InspectMemory(nested_common, nested_common_size, &composed_anim_info));
    CHECK(PortPak_GetEntry(nested_common, nested_common_size, &composed_anim_info,
                           7u, &nested_common_entry));
    nested_camera = nested_common + nested_common_entry.offset;
    nested_camera_size = nested_common_entry.size;
    CHECK(PortPak_InspectMemory(nested_camera, nested_camera_size, &composed_anim_info));
    CHECK(PortPak_GetEntry(nested_camera, nested_camera_size, &composed_anim_info,
                           2u, &nested_camera_entry));
    CHECK(nested_camera_entry.size == 0u); /* no replacement: retain the base's empty loop slot */
    free(composed_effects);
    composed_effects = NULL;
    composed_effects_size = 0u;
    companion_size = make_empty_pak(companion, sizeof(companion), PORT_ZW_EFFECT_MAX_PART_COUNT + 1u);
    CHECK(companion_size != 0u);
    CHECK(!PortZwPak_InspectEffectsFile(companion, companion_size, &companion_info));

    memset(anim_raw, 0, sizeof(anim_raw));
    put_le16(anim_raw + 2u, 10u);
    anim_bpe_size = make_identity_bpe(anim_raw, PORT_ZW_ANIM_HEADER_SIZE,
                                      anim_bpe, sizeof(anim_bpe));
    CHECK(anim_bpe_size != 0u);
    companion_size = make_pak_with_first_entry(companion, sizeof(companion),
                                                PORT_ZW_ANIM_MIN_PART_COUNT,
                                                anim_bpe, anim_bpe_size);
    CHECK(companion_size != 0u);
    CHECK(PortZwPak_ValidateAnimationPayloads(companion, companion_size,
                                               anim_scratch, sizeof(anim_scratch), &anim_pak_info));
    CHECK(anim_pak_info.decoded_entries == 1u && anim_pak_info.max_raw_size == PORT_ZW_ANIM_HEADER_SIZE);
    CHECK(anim_pak_info.total_tracks == 0u && anim_pak_info.total_events == 0u);

    memset(anim_raw, 0, sizeof(anim_raw));
    put_le16(anim_raw + 2u, 10u);
    put_le16(anim_raw + 6u, PORT_ZW_ANIM_HEADER_SIZE / 4u);
    put_le16(anim_raw + PORT_ZW_ANIM_HEADER_SIZE, 1u); /* rotation-only track */
    put_le16(anim_raw + PORT_ZW_ANIM_HEADER_SIZE + 2u, 1u);
    anim_bpe_size = make_identity_bpe(anim_raw, PORT_ZW_ANIM_HEADER_SIZE + 12u,
                                      anim_bpe, sizeof(anim_bpe));
    CHECK(anim_bpe_size != 0u);
    companion_size = make_pak_with_first_entry(companion, sizeof(companion),
                                                PORT_ZW_ANIM_MIN_PART_COUNT,
                                                anim_bpe, anim_bpe_size);
    CHECK(PortZwPak_ValidateAnimationPayloads(companion, companion_size,
                                               anim_scratch, sizeof(anim_scratch), &anim_pak_info));
    CHECK(anim_pak_info.total_tracks == 1u);

    /* Compose the first animation part from a donor, preserving packed bytes. */
    anim_range.pak_bytes = companion;
    anim_range.pak_size = companion_size;
    anim_range.source_first_part = 0u;
    anim_range.destination_first_part = 1u;
    anim_range.part_count = 1u;
    CHECK(PortZwAnim_BuildComposedPak(companion, companion_size,
                                      &anim_range, 1u, anim_scratch, sizeof(anim_scratch),
                                      &composed_anim, &composed_anim_size, &anim_pak_info));
    CHECK(composed_anim != NULL && composed_anim_size != 0u);
    CHECK(PortPak_InspectMemory(composed_anim, composed_anim_size, &composed_anim_info));
    CHECK(PortPak_InspectMemory(companion, companion_size, &composed_anim_info));
    CHECK(PortPak_GetEntry(companion, companion_size, &composed_anim_info, 0u, &source_anim_entry));
    CHECK(PortPak_InspectMemory(composed_anim, composed_anim_size, &composed_anim_info));
    CHECK(PortPak_GetEntry(composed_anim, composed_anim_size, &composed_anim_info, 1u, &output_anim_entry));
    CHECK(source_anim_entry.size == output_anim_entry.size);
    CHECK(memcmp((const unsigned char *)companion + source_anim_entry.offset,
                 (const unsigned char *)composed_anim + output_anim_entry.offset,
                 source_anim_entry.size) == 0);
    free(composed_anim);
    composed_anim = NULL;
    composed_anim_size = 0u;
    anim_range.source_first_part = PORT_ZW_ANIM_MIN_PART_COUNT;
    CHECK(!PortZwAnim_BuildComposedPak(companion, companion_size,
                                       &anim_range, 1u, anim_scratch, sizeof(anim_scratch),
                                       &composed_anim, &composed_anim_size, &anim_pak_info));
    CHECK(composed_anim == NULL && composed_anim_size == 0u);

    /* The WarriorSpec adapter applies explicit skill/stance overrides after its
       nine optional category banks, retaining the generic source->destination map. */
    memset(&warrior_anim_spec, 0, sizeof(warrior_anim_spec));
    anim_range.pak_bytes = companion;
    anim_range.pak_size = companion_size;
    anim_range.source_first_part = 0u;
    anim_range.destination_first_part = 1u;
    anim_range.part_count = 1u;
    warrior_anim_spec.overrides = &anim_range;
    warrior_anim_spec.override_count = 1u;
    warrior_anim_spec.category_paks[PORT_ZW_ANIM_MOVE] = move_companion;
    warrior_anim_spec.category_sizes[PORT_ZW_ANIM_MOVE] =
        make_pak_with_entry_at(move_companion, sizeof(move_companion),
                               PORT_ZW_ANIM_MIN_PART_COUNT, 0x0eu,
                               anim_bpe, anim_bpe_size);
    CHECK(warrior_anim_spec.category_sizes[PORT_ZW_ANIM_MOVE] != 0u);
    warrior_anim_spec.skill_paks[0] = skill_companion;
    warrior_anim_spec.skill_sizes[0] =
        make_pak_with_entry_at(skill_companion, sizeof(skill_companion),
                               PORT_ZW_ANIM_MIN_PART_COUNT, 0x104u,
                               anim_bpe, anim_bpe_size);
    warrior_anim_spec.skill_from[0] = 1u;
    CHECK(warrior_anim_spec.skill_sizes[0] != 0u);
    CHECK(PortZwAnim_BuildWarriorPak(companion, companion_size, &warrior_anim_spec,
                                     anim_scratch, sizeof(anim_scratch),
                                     &composed_anim, &composed_anim_size, &anim_pak_info));
    CHECK(composed_anim != NULL && composed_anim_size != 0u);
    CHECK(PortPak_InspectMemory(move_companion,
                                warrior_anim_spec.category_sizes[PORT_ZW_ANIM_MOVE],
                                &composed_anim_info));
    CHECK(PortPak_GetEntry(move_companion,
                           warrior_anim_spec.category_sizes[PORT_ZW_ANIM_MOVE],
                           &composed_anim_info, 0x0eu, &source_anim_entry));
    CHECK(PortPak_InspectMemory(composed_anim, composed_anim_size, &composed_anim_info));
    CHECK(PortPak_GetEntry(composed_anim, composed_anim_size,
                           &composed_anim_info, 0x0eu, &output_anim_entry));
    CHECK(source_anim_entry.size == output_anim_entry.size);
    CHECK(memcmp(move_companion + source_anim_entry.offset,
                 (const unsigned char *)composed_anim + output_anim_entry.offset,
                 source_anim_entry.size) == 0);
    CHECK(PortPak_InspectMemory(skill_companion,
                                warrior_anim_spec.skill_sizes[0], &composed_anim_info));
    CHECK(PortPak_GetEntry(skill_companion, warrior_anim_spec.skill_sizes[0],
                           &composed_anim_info, 0x104u, &source_anim_entry));
    CHECK(PortPak_InspectMemory(composed_anim, composed_anim_size, &composed_anim_info));
    CHECK(PortPak_GetEntry(composed_anim, composed_anim_size,
                           &composed_anim_info, 0x103u, &output_anim_entry));
    CHECK(source_anim_entry.size == output_anim_entry.size);
    CHECK(memcmp(skill_companion + source_anim_entry.offset,
                 (const unsigned char *)composed_anim + output_anim_entry.offset,
                 source_anim_entry.size) == 0);
    free(composed_anim);
    composed_anim = NULL;
    composed_anim_size = 0u;
    warrior_anim_spec.override_count = PORT_ZW_ANIM_MAX_WARRIOR_RANGES + 1u;
    CHECK(!PortZwAnim_BuildWarriorPak(companion, companion_size, &warrior_anim_spec,
                                      anim_scratch, sizeof(anim_scratch),
                                      &composed_anim, &composed_anim_size, &anim_pak_info));
    CHECK(composed_anim == NULL && composed_anim_size == 0u);

    put_le16(anim_raw + 6u, 0xffffu); /* track pointer outside the decoded animation */
    anim_bpe_size = make_identity_bpe(anim_raw, PORT_ZW_ANIM_HEADER_SIZE + 12u,
                                      anim_bpe, sizeof(anim_bpe));
    CHECK(anim_bpe_size != 0u);
    companion_size = make_pak_with_first_entry(companion, sizeof(companion),
                                                PORT_ZW_ANIM_MIN_PART_COUNT,
                                                anim_bpe, anim_bpe_size);
    CHECK(!PortZwPak_ValidateAnimationPayloads(companion, companion_size,
                                                anim_scratch, sizeof(anim_scratch), &anim_pak_info));

    memset(anim_raw, 0, sizeof(anim_raw));
    put_le16(anim_raw + 2u, 10u);
    anim_raw[1] = 1u;
    put_le32(anim_raw + PORT_ZW_ANIM_HEADER_SIZE, 1u); /* hit begin */
    put_le16(anim_raw + PORT_ZW_ANIM_HEADER_SIZE + 8u, 5u);
    put_le16(anim_raw + PORT_ZW_ANIM_HEADER_SIZE + 10u,
             (PORT_ZW_ANIM_HEADER_SIZE + PORT_ZW_ANIM_EVENT_SIZE) / 4u);
    anim_bpe_size = make_identity_bpe(anim_raw,
                                      PORT_ZW_ANIM_HEADER_SIZE + PORT_ZW_ANIM_EVENT_SIZE +
                                          PORT_ZW_ANIM_SHAPE_SIZE,
                                      anim_bpe, sizeof(anim_bpe));
    CHECK(anim_bpe_size != 0u);
    companion_size = make_pak_with_first_entry(companion, sizeof(companion),
                                                PORT_ZW_ANIM_MIN_PART_COUNT,
                                                anim_bpe, anim_bpe_size);
    CHECK(PortZwPak_ValidateAnimationPayloads(companion, companion_size,
                                               anim_scratch, sizeof(anim_scratch), &anim_pak_info));
    CHECK(anim_pak_info.total_events == 1u);

    put_le32(anim_bpe + 4u, 0xffffffffu); /* packed size must stay inside its PAK entry */
    companion_size = make_pak_with_first_entry(companion, sizeof(companion),
                                                PORT_ZW_ANIM_MIN_PART_COUNT,
                                                anim_bpe, anim_bpe_size);
    CHECK(!PortZwPak_ValidateAnimationPayloads(companion, companion_size,
                                                anim_scratch, sizeof(anim_scratch), &anim_pak_info));
    put_le32(anim_bpe, PORT_ZW_ANIM_RAW_MAX_SIZE + 1u); /* decoded layer buffer is 0xC000 */
    put_le32(anim_bpe + 4u, (uint32_t)anim_bpe_size);
    companion_size = make_pak_with_first_entry(companion, sizeof(companion),
                                                PORT_ZW_ANIM_MIN_PART_COUNT,
                                                anim_bpe, anim_bpe_size);
    CHECK(!PortZwPak_ValidateAnimationPayloads(companion, companion_size,
                                                anim_scratch, sizeof(anim_scratch), &anim_pak_info));

    memset(anim_raw, 0, sizeof(anim_raw));
    put_le16(anim_raw + 2u, 10u);
    anim_raw[1] = 1u;
    put_le32(anim_raw + PORT_ZW_ANIM_HEADER_SIZE, 1u); /* hit begin */
    put_le16(anim_raw + PORT_ZW_ANIM_HEADER_SIZE + 8u, 5u);
    put_le16(anim_raw + PORT_ZW_ANIM_HEADER_SIZE + 10u, 0xffffu); /* invalid shape offset */
    anim_bpe_size = make_identity_bpe(anim_raw, PORT_ZW_ANIM_HEADER_SIZE + PORT_ZW_ANIM_EVENT_SIZE,
                                      anim_bpe, sizeof(anim_bpe));
    CHECK(anim_bpe_size != 0u);
    companion_size = make_pak_with_first_entry(companion, sizeof(companion),
                                                PORT_ZW_ANIM_MIN_PART_COUNT,
                                                anim_bpe, anim_bpe_size);
    CHECK(!PortZwPak_ValidateAnimationPayloads(companion, companion_size,
                                                anim_scratch, sizeof(anim_scratch), &anim_pak_info));

    memset(parts, 0, sizeof(parts));
    memcpy(metadata, "BT3WARRI", 8);
    put_le32(metadata + 8, 0x3f800000u);
    put_le32(metadata + 12, 1u);
    put_le32(metadata + 16, 0x00010002u);
    put_le32(metadata + 20, 0x3f800000u);
    parts[PORT_ZW_MODEL_METADATA_PART].bytes = metadata;
    parts[PORT_ZW_MODEL_METADATA_PART].size = sizeof(metadata);
    parts[2].bytes = NULL; /* populated below after the mesh fixture is built */
    parts[0].bytes = tiny;
    parts[0].size = sizeof(tiny);

    put_le32(texture_table, 2u);
    put_le32(texture_table + 4u, 8u);
    put_le32(texture_table + 8u, 0x120u);
    put_le32(texture_table + 12u, 0x40u);
    put_le32(texture_table + 0x20u, 0x28u);
    put_le32(texture_table + 0x24u, 0x48u);
    put_le32(texture_table + 0x28u, 0x80u);
    put_le32(texture_table + 0x2cu, 0xa0u);
    put_le32(texture_table + 0x40u, 0x1234u);
    put_le32(texture_table + 0x44u, 1u);
    put_le32(texture_table + 0x80u, 0x55u);
    put_le32(texture_table + 0x84u, 0x09u);
    CHECK(PortZwTexture_Inspect(texture_table, sizeof(texture_table), &texture_info));
    CHECK(texture_info.entry_count == 2u);
    CHECK(texture_info.entries_offset == 0x20u);
    CHECK(texture_info.base_pixel_block == 0x120u);
    CHECK(texture_info.entries[0].pixel_offset_words == 0x28u);
    CHECK(texture_info.entries[0].palette_offset_words == 0x48u);
    CHECK(texture_info.entries[0].pixel_size == 0x80u);
    CHECK(texture_info.entries[0].palette_size == 0xa0u);
    put_le32(texture_table + 0x20u, 0xffffffffu);
    CHECK(!PortZwTexture_Inspect(texture_table, sizeof(texture_table), &texture_info));
    put_le32(texture_table + 0x20u, 0x28u);
    put_le32(texture_table + 0x24u, 0xffffffffu);
    CHECK(!PortZwTexture_Inspect(texture_table, sizeof(texture_table), &texture_info));
    put_le32(texture_table + 0x24u, 0x48u);
    CHECK(PortZwTexture_Inspect(texture_table, sizeof(texture_table), &texture_info));
    CHECK(PortZwTexture_FindPicture(&texture_info, 0x00011234u, &resolved_entry));
    CHECK(resolved_entry == 0u);
    CHECK(PortZwTexture_FindRamp(&texture_info, 0x55u, &resolved_entry));
    CHECK(resolved_entry == 1u);

    {
        unsigned char source_texture_a[0x620u] = {0};
        unsigned char source_texture_b[0x620u] = {0};
        PortZwTextureSource sources[2];
        PortZwTextureRemap remap;
        PortZwTextureRemap invalid_remap;
        PortZwTextureInfo packed_info;
        void *packed = NULL;
        size_t packed_size = 0u;
        uint32_t entry;

        {
            unsigned char *fixtures[2] = {source_texture_a, source_texture_b};
            uint32_t f;
            for (f = 0; f < 2u; ++f) {
                unsigned char *fixture = fixtures[f];
                uint32_t pixel = f == 0u ? 0x11u : 0x77u;
                put_le32(fixture + 0x00u, 2u);
                put_le32(fixture + 0x04u, 8u);
                put_le32(fixture + 0x08u, 0x100u);
                put_le32(fixture + 0x0cu, 0x80u);
                /* Picture entry. */
                put_le32(fixture + 0x20u, 0x28u);
                put_le32(fixture + 0x24u, 0x48u);
                put_le32(fixture + 0x28u, 0x80u);
                put_le32(fixture + 0x2cu, 0xa0u);
                put_le32(fixture + 0x30u, 0x10u);
                put_le32(fixture + 0x34u, 0x08u);
                put_le32(fixture + 0x40u, 0x08u);
                put_le32(fixture + 0x44u, 0x04u);
                /* Ramp entry, stored after the picture range. */
                put_le32(fixture + 0x60u, 0x70u);
                put_le32(fixture + 0x68u, 0x460u);
                put_le32(fixture + 0x70u, 0x04u);
                put_le32(fixture + 0x80u, 0x55u);
                memset(fixture + 0xa0u, (int)pixel, 0x80u);
                memset(fixture + 0x120u, (int)(pixel + 1u), 0xa0u);
                memset(fixture + 0x1c0u, (int)(pixel + 2u), 0x460u);
                sources[f].bytes = fixture;
                sources[f].size = sizeof(source_texture_a);
                sources[f].picture_count = 1u;
                sources[f].ramp_count = 1u;
            }
        }
        memset(&remap, 0, sizeof(remap));
        remap.picture_count = 2u;
        remap.pictures[0].source_origin = 0;
        remap.pictures[0].source_key = 0x00040008u;
        remap.pictures[1].source_origin = 1;
        remap.pictures[1].source_key = 0x00040008u;
        remap.ramp_count = 1u;
        remap.ramps[0].source_origin = 0;
        remap.ramps[0].source_key = 0x55u;

        CHECK(PortZwTexture_BuildPacked(sources, 2u, &remap, &packed, &packed_size));
        CHECK(packed != NULL && packed_size > 0x200u);
        CHECK(remap.pictures[0].destination_key == 0u);
        CHECK(remap.pictures[1].destination_key == (0x10u | (0x08u << 16)));
        CHECK(remap.ramps[0].destination_key == 0u);
        CHECK(PortZwTexture_Inspect(packed, packed_size, &packed_info));
        CHECK(packed_info.entry_count == 3u);
        CHECK(packed_info.base_pixel_block == 0x20u);
        CHECK(packed_info.base_palette_block == 0x10u);
        CHECK(packed_info.entries[0].pixel_block_offset == 0u);
        CHECK(packed_info.entries[0].palette_block_offset == 0u);
        CHECK(packed_info.entries[1].pixel_block_offset == 0x10u);
        CHECK(packed_info.entries[1].palette_block_offset == 0x08u);
        CHECK(packed_info.entries[2].pixel_block_offset == 0u);
        CHECK(packed_info.entries[0].pixel_offset_words * 4u != 0u);
        CHECK(((const unsigned char *)packed)[packed_info.entries[0].pixel_offset_words * 4u] == 0x11u);
        CHECK(((const unsigned char *)packed)[packed_info.entries[1].pixel_offset_words * 4u] == 0x77u);
        CHECK(((const unsigned char *)packed)[packed_info.entries[2].pixel_offset_words * 4u] == 0x13u);
        CHECK(PortZwTexture_FindPicture(&packed_info, remap.pictures[1].destination_key, &entry));
        CHECK(entry == 1u);
        CHECK(packed_info.entries[2].pixel_block_offset == remap.ramps[0].destination_key);

        {
            PortZwTextureRemap face_remap = remap;
            PortZwTextureInfo face_info;
            void *face_packed = NULL;
            size_t face_size = 0u;
            face_remap.has_face = 1u;
            face_remap.face_source_origin = 0;
            face_remap.face_source_index = 0u;
            face_remap.has_fade = 1u;
            face_remap.fade_source_origin = 1;
            face_remap.fade_source_index = 0u;
            CHECK(PortZwTexture_BuildPacked(sources, 2u, &face_remap, &face_packed, &face_size));
            CHECK(face_remap.face_output_index == 0u);
            CHECK(face_remap.fade_output_index == 1u);
            CHECK(face_remap.pictures[0].destination_key == 0x00040008u);
            CHECK(face_remap.pictures[1].destination_key == (0x18u | (0x0cu << 16)));
            CHECK(PortZwTexture_Inspect(face_packed, face_size, &face_info));
            CHECK(face_info.base_pixel_block == 0x28u);
            CHECK(face_info.base_palette_block == 0x14u);
            CHECK(face_info.entries[0].pixel_block_offset == 0x08u);
            CHECK(face_info.entries[0].palette_block_offset == 0x04u);
            CHECK(face_info.entries[1].pixel_block_offset == 0x18u);
            CHECK(face_info.entries[1].palette_block_offset == 0x0cu);
            free(face_packed);
        }
        {
            PortZwTextureRemap face_only;
            PortZwTextureInfo face_only_info;
            void *face_only_packed = NULL;
            size_t face_only_size = 0u;
            memset(&face_only, 0, sizeof(face_only));
            face_only.has_face = 1u;
            face_only.face_source_origin = 0;
            face_only.face_source_index = 0u;
            CHECK(PortZwTexture_BuildPacked(sources, 2u, &face_only,
                                            &face_only_packed, &face_only_size));
            CHECK(face_only.picture_count == 1u && face_only.face_output_index == 0u);
            CHECK(PortZwTexture_Inspect(face_only_packed, face_only_size, &face_only_info));
            CHECK(face_only_info.entry_count == 1u);
            CHECK(face_only_info.entries[0].pixel_block_offset == 0x08u);
            free(face_only_packed);
        }
        {
            PortZwTextureRemap fade_only;
            PortZwTextureInfo fade_only_info;
            void *fade_only_packed = NULL;
            size_t fade_only_size = 0u;
            memset(&fade_only, 0, sizeof(fade_only));
            fade_only.has_fade = 1u;
            fade_only.fade_source_origin = 0;
            fade_only.fade_source_index = 0u;
            CHECK(PortZwTexture_BuildPacked(sources, 2u, &fade_only,
                                            &fade_only_packed, &fade_only_size));
            CHECK(fade_only.picture_count == 1u && fade_only.fade_output_index == 0u);
            CHECK(PortZwTexture_Inspect(fade_only_packed, fade_only_size, &fade_only_info));
            CHECK(fade_only_info.entry_count == 1u);
            free(fade_only_packed);
        }

        invalid_remap = remap;
        sources[1].picture_count = 0u;
        packed_size = 123u;
        CHECK(!PortZwTexture_BuildPacked(sources, 2u, &invalid_remap, &pak, &packed_size));
        CHECK(pak == NULL && packed_size == 0u);
        CHECK(invalid_remap.pictures[0].destination_key == remap.pictures[0].destination_key);
        sources[1].picture_count = 1u;
        invalid_remap = remap;
        invalid_remap.pictures[1].source_origin = 0;
        CHECK(!PortZwTexture_BuildPacked(sources, 2u, &invalid_remap, &pak, &packed_size));
        CHECK(pak == NULL && packed_size == 0u);
        invalid_remap = remap;
        put_le32(source_texture_b + 0x30u, PORT_ZW_TEXTURE_PIXEL_BLOCK_LIMIT);
        CHECK(!PortZwTexture_BuildPacked(sources, 2u, &invalid_remap, &pak, &packed_size));
        CHECK(pak == NULL && packed_size == 0u);
        put_le32(source_texture_b + 0x30u, 0x10u);
        free(packed);
    }
    CHECK(!PortZwTexture_FindPicture(&texture_info, 0x00021234u, &resolved_entry));
    put_le32(texture_table, PORT_ZW_TEXTURE_MAX_ENTRIES + 1u);
    CHECK(!PortZwTexture_Inspect(texture_table, sizeof(texture_table), &texture_info));
    put_le32(texture_table, 2u); /* restore the valid fixture before embedding it in the model PAK */

    make_mesh_header(mesh, sizeof(mesh), 0x90u);
    mesh[0x4eu] = 0u; /* first texture in the model's material range */
    mesh[0x4fu] = 2u; /* two texture entries belong to material slots */
    mesh[0x54u] = 1u; /* texture index 1 is exempt from CLUT alpha patching */
    /* First node has one DMA packet containing a single VIF vertex batch. */
    put_le32(mesh + 0x90u, 0x100u);
    put_le32(mesh + 0x98u, 1u);
    mesh[0x90u + 0x0au] = 0u; /* required root node */
    put_le32(mesh + 0xf0u, 0x60000009u); /* DMA END, nine quadwords */
    put_le32(mesh + 0xf8u, PORT_ZW_MODEL_VIF_BATCH);
    put_le32(mesh + 0xf8u + 5u * 4u, 0x00001234u);
    put_le32(mesh + 0xf8u + 6u * 4u, 0x00000020u);
    put_le32(mesh + 0xf8u + 10u * 4u, 0x00000aa0u); /* ramp block key 0x55 */
    put_le32(mesh + 0xf8u + 13u * 4u, 1u); /* one vertex */
    put_le_float(mesh + 0xf8u + 22u * 4u, 1.0f);
    put_le_float(mesh + 0xf8u + 23u * 4u, 2.0f);
    put_le_float(mesh + 0xf8u + 24u * 4u, 3.0f);
    put_le_float(mesh + 0xf8u + 25u * 4u, 0.75f);
    put_le_float(mesh + 0xf8u + 26u * 4u, 0.0f);
    put_le_float(mesh + 0xf8u + 27u * 4u, 1.0f);
    put_le_float(mesh + 0xf8u + 28u * 4u, 0.0f);
    put_le_float(mesh + 0xf8u + 29u * 4u, 0.25f);
    put_le_float(mesh + 0xf8u + 30u * 4u, 0.75f);
    put_le_float(mesh + 0xf8u + 31u * 4u, 1.0f);
    put_le_float(mesh + 0xf8u + 32u * 4u, 0.0f);
    put_le32(mesh + 0xf8u + 34u * 4u, PORT_ZW_MODEL_VIF_END); /* native VIF chain terminator */
    put_le32(mesh + 0x190u, 0x40u);
    mesh[0x190u + 4u] = 1u;
    mesh[0x190u + 0x0au] = 0x47u;
    put_le32(mesh + 0x1d0u, 0x40u);
    mesh[0x1d0u + 4u] = 1u;
    mesh[0x1d0u + 6u] = 1u;
    mesh[0x1d0u + 0x0au] = 0x48u;
    put_le32(mesh + 0x70u, 0x210u); /* native seam section */
    put_le32(mesh + 0x210u, 3u); /* seam vertices */
    put_le32(mesh + 0x214u, 1u); /* seam triangles */
    put_le32(mesh + 0x218u, 0x220u);
    put_le32(mesh + 0x21cu, 0x370u);
    for (i = 0; i < 3u; ++i) {
        unsigned char *vtx = mesh + 0x220u + (size_t)i * PORT_ZW_MODEL_SEAM_VERTEX_STRIDE;
        put_le_float(vtx + 0x00u, (float)i);
        put_le_float(vtx + 0x04u, 0.0f);
        put_le_float(vtx + 0x08u, 0.0f);
        put_le_float(vtx + 0x0cu, 0.5f);
        put_le_float(vtx + 0x10u, 0.0f);
        put_le_float(vtx + 0x14u, 1.0f);
        put_le_float(vtx + 0x18u, 0.0f);
        put_le32(vtx + 0x1cu, 0u); /* seam follows the required root node */
        put_le_float(vtx + 0x20u, (float)i * 0.5f);
        put_le_float(vtx + 0x24u, 0.0f);
        put_le_float(vtx + 0x28u, 0.0f);
        put_le_float(vtx + 0x2cu, 0.0f);
    }
    put_le32(mesh + 0x370u, 0u);
    put_le32(mesh + 0x374u, 1u);
    put_le32(mesh + 0x378u, 2u);
    put_le64(mesh + 0x380u, ((uint64_t)1u << 37) | 0x1234u);
    put_le64(mesh + 0x388u, (uint64_t)0x55u << 37);
    parts[2].bytes = mesh;
    parts[2].size = sizeof(mesh);
    parts[11].bytes = texture_table;
    parts[11].size = sizeof(texture_table);
    chain_table[0] = 0x47u;
    chain_table[1] = 0xffu; /* unused chain slot */
    chain_table[0x2f0u] = 0x48u;
    chain_table[0x2f1u] = 0xffu;
    parts[22].bytes = chain_table;
    parts[22].size = sizeof(chain_table);
    parts[23].bytes = lab_super;
    parts[23].size = sizeof(lab_super);
    parts[24].bytes = lab_skill;
    parts[24].size = sizeof(lab_skill);

    CHECK(PortZwPak_BuildModel(parts, &pak, &pak_size));
    CHECK(pak != NULL && pak_size > 0);
    CHECK(PortZwPak_InspectModel(pak, pak_size, &info));
    {
        PortZwModelPart body_parts[PORT_ZW_MODEL_PART_COUNT];
        PortZwModelPart moves_parts[PORT_ZW_MODEL_PART_COUNT];
        PortZwModelPart voice_parts[PORT_ZW_MODEL_PART_COUNT];
        PortZwModelPart style_parts[PORT_ZW_MODEL_PART_COUNT];
        unsigned char body0[3] = {0x11u, 0x12u, 0x13u};
        unsigned char moves0[3] = {0x21u, 0x22u, 0x23u};
        unsigned char voice0[3] = {0x31u, 0x32u, 0x33u};
        unsigned char style0[3] = {0x41u, 0x42u, 0x43u};
        unsigned char body17[0x80], moves17[0x80], voice17[0x80], style17[0x80];
        unsigned char body52[0x80], moves52[0x80], voice52[0x80], style52[0x80];
        unsigned char body_super[sizeof(lab_super)], moves_super[sizeof(lab_super)];
        unsigned char voice_super[sizeof(lab_super)], style_super[sizeof(lab_super)];
        void *body_pak = NULL, *moves_pak = NULL, *voice_pak = NULL, *style_pak = NULL;
        void *warrior_pak = NULL;
        size_t body_size = 0u, moves_size = 0u, voice_size = 0u, style_size = 0u;
        size_t warrior_size = 0u;
        PortZwPakInfo warrior_info;
        PortPakEntryInfo entry0, entry17, entry22, entry23, entry52;
        memset(body_parts, 0, sizeof(body_parts));
        memcpy(body_parts, parts, sizeof(parts));
        memcpy(moves_parts, parts, sizeof(parts));
        memcpy(voice_parts, parts, sizeof(parts));
        memcpy(style_parts, parts, sizeof(parts));
        memset(body17, 0x11, sizeof(body17));
        memset(moves17, 0x22, sizeof(moves17));
        memset(voice17, 0x33, sizeof(voice17));
        memset(style17, 0x44, sizeof(style17));
        memset(body52, 0x51, sizeof(body52));
        memset(moves52, 0x52, sizeof(moves52));
        memset(voice52, 0x53, sizeof(voice52));
        memset(style52, 0x54, sizeof(style52));
        memcpy(body_super, lab_super, sizeof(body_super));
        memcpy(moves_super, lab_super, sizeof(moves_super));
        memcpy(voice_super, lab_super, sizeof(voice_super));
        memcpy(style_super, lab_super, sizeof(style_super));
        for (i = 0u; i < 8u; ++i) body17[4u + i] = (unsigned char)(0xa0u + i);
        for (i = 0u; i < 0x30u; ++i) style17[0x28u + i] = (unsigned char)(0xd0u + (i & 0x0fu));
        body_super[sizeof(body_super) - 1u] = 0xa1u;
        moves_super[sizeof(moves_super) - 1u] = 0xb2u;
        voice_super[sizeof(voice_super) - 1u] = 0xc3u;
        style_super[sizeof(style_super) - 1u] = 0xd4u;
        body_parts[0].bytes = body0; body_parts[0].size = sizeof(body0);
        moves_parts[0].bytes = moves0; moves_parts[0].size = sizeof(moves0);
        voice_parts[0].bytes = voice0; voice_parts[0].size = sizeof(voice0);
        style_parts[0].bytes = style0; style_parts[0].size = sizeof(style0);
        body_parts[17].bytes = body17; body_parts[17].size = sizeof(body17);
        moves_parts[17].bytes = moves17; moves_parts[17].size = sizeof(moves17);
        voice_parts[17].bytes = voice17; voice_parts[17].size = sizeof(voice17);
        style_parts[17].bytes = style17; style_parts[17].size = sizeof(style17);
        body_parts[52].bytes = body52; body_parts[52].size = sizeof(body52);
        moves_parts[52].bytes = moves52; moves_parts[52].size = sizeof(moves52);
        voice_parts[52].bytes = voice52; voice_parts[52].size = sizeof(voice52);
        style_parts[52].bytes = style52; style_parts[52].size = sizeof(style52);
        body_parts[23].bytes = body_super; body_parts[23].size = sizeof(body_super);
        moves_parts[23].bytes = moves_super; moves_parts[23].size = sizeof(moves_super);
        voice_parts[23].bytes = voice_super; voice_parts[23].size = sizeof(voice_super);
        style_parts[23].bytes = style_super; style_parts[23].size = sizeof(style_super);
        CHECK(PortZwPak_BuildModel(body_parts, &body_pak, &body_size));
        CHECK(PortZwPak_BuildModel(moves_parts, &moves_pak, &moves_size));
        CHECK(PortZwPak_BuildModel(voice_parts, &voice_pak, &voice_size));
        CHECK(PortZwPak_BuildModel(style_parts, &style_pak, &style_size));
        CHECK(PortZwPak_BuildWarriorBaseModel(body_pak, body_size,
              moves_pak, moves_size, voice_pak, voice_size,
              style_pak, style_size, &warrior_pak, &warrior_size));
        CHECK(PortZwPak_InspectModel(warrior_pak, warrior_size, &warrior_info));
        CHECK(PortPak_GetEntry(warrior_pak, warrior_size, &warrior_info.pak, 0u, &entry0));
        CHECK(PortPak_GetEntry(warrior_pak, warrior_size, &warrior_info.pak, 17u, &entry17));
        CHECK(PortPak_GetEntry(warrior_pak, warrior_size, &warrior_info.pak, 22u, &entry22));
        CHECK(PortPak_GetEntry(warrior_pak, warrior_size, &warrior_info.pak, 23u, &entry23));
        CHECK(PortPak_GetEntry(warrior_pak, warrior_size, &warrior_info.pak, 52u, &entry52));
        CHECK(memcmp((unsigned char *)warrior_pak + entry0.offset, body0, sizeof(body0)) == 0);
        CHECK(memcmp((unsigned char *)warrior_pak + entry17.offset + 4u, body17 + 4u, 8u) == 0);
        CHECK(((unsigned char *)warrior_pak)[entry17.offset + 0x10u] == moves17[0x10u]);
        CHECK(memcmp((unsigned char *)warrior_pak + entry17.offset + 0x28u,
                     style17 + 0x28u, 0x30u) == 0);
        CHECK(memcmp((unsigned char *)warrior_pak + entry22.offset,
                     chain_table, sizeof(chain_table)) == 0);
        CHECK(((unsigned char *)warrior_pak)[entry23.offset + sizeof(moves_super) - 1u] ==
              moves_super[sizeof(moves_super) - 1u]);
        CHECK(memcmp((unsigned char *)warrior_pak + entry52.offset, voice52,
                     sizeof(voice52)) == 0);
        free(body_pak); free(moves_pak); free(voice_pak); free(style_pak); free(warrior_pak);
    }
    CHECK(info.pak.entry_count == PORT_ZW_MODEL_PART_COUNT);
    CHECK(info.has_warrior_metadata);
    CHECK(info.metadata_range_count == 1u);
    CHECK(info.ranges[0].first_motion == 2u);
    CHECK(info.ranges[0].motion_count == 1u);
    CHECK(info.ranges[0].scale > 0.99f && info.ranges[0].scale < 1.01f);
    CHECK(!info.has_tail_clip && info.tail_clip_size == 0u);
    CHECK(PortPak_GetEntry(pak, pak_size, &info.pak, PORT_ZW_MODEL_METADATA_PART,
                           &source_anim_entry));
    ((unsigned char *)pak)[source_anim_entry.offset + 0x18u] = 0x7fu;
    CHECK(PortZwPak_InspectModel(pak, pak_size, &info));
    CHECK(info.has_tail_clip && info.tail_clip_size == 0x28u);
    ((unsigned char *)pak)[source_anim_entry.offset + 0x18u] = 0u;
    CHECK(PortZwPak_InspectModel(pak, pak_size, &info));
    CHECK(!info.has_tail_clip && info.tail_clip_size == 0u);
    CHECK(info.motion_scale > 0.99f && info.motion_scale < 1.01f);
    CHECK(info.metadata_size == 0x40u);
    CHECK(PortZwModel_InspectMesh(mesh, sizeof(mesh), &model_info));
    CHECK(model_info.seams.vertex_count == 3u);
    CHECK(PortZwPak_InspectMeshPart(pak, pak_size, &model_info));
    CHECK(PortZwPak_InspectTexturePart(pak, pak_size, &texture_info));
    CHECK(texture_info.entry_count == 2u && texture_info.entries[0].pixel_size == 0x80u);
    CHECK(PortZwPak_InspectChainPart(pak, pak_size, &chain_info));
    CHECK(PortZwPak_ValidateNativeTextureBinding(pak, pak_size));
    memset(&model_lab_spec, 0, sizeof(model_lab_spec));
    model_lab_spec.set[2] = (1u << 0);
    model_lab_spec.values[2][0] = 300;
    CHECK(PortZwPak_BuildModelWithLab(pak, pak_size, &model_lab_spec,
                                      &model_lab_pak, &model_lab_pak_size));
    {
        PortZwPakInfo lab_model_info;
        PortPakEntryInfo lab_super_entry;
        int32_t patched_damage;
        CHECK(PortZwPak_InspectModel(model_lab_pak, model_lab_pak_size, &lab_model_info));
        CHECK(PortPak_GetEntry(model_lab_pak, model_lab_pak_size, &lab_model_info.pak,
                               23u, &lab_super_entry));
        memcpy(&patched_damage, (unsigned char *)model_lab_pak +
               lab_super_entry.offset + 0x184u, sizeof(patched_damage));
        CHECK(patched_damage == 300);
    }
    free(model_lab_pak);
    model_lab_pak = NULL;
    model_lab_pak_size = 0u;
    CHECK(PortZwPak_BuildComposedModel(pak, pak_size, mesh, sizeof(mesh),
                                       texture_table, sizeof(texture_table),
                                       &composed_pak, &composed_pak_size));
    CHECK(composed_pak != NULL && composed_pak_size > 0u);
    {
        PortZwPakInfo composed_info;
        PortZwModelInfo composed_model;
        PortZwTextureInfo composed_textures;
        PortZwChainInfo composed_chains;
        PortPakEntryInfo base_part, mesh_part, texture_part;
        CHECK(PortZwPak_InspectModel(composed_pak, composed_pak_size, &composed_info));
        CHECK(PortZwPak_ValidateNativeModel(composed_pak, composed_pak_size,
                                             &composed_model, &composed_textures,
                                             &composed_chains));
        CHECK(PortPak_GetEntry(composed_pak, composed_pak_size, &composed_info.pak, 0u, &base_part));
        CHECK(base_part.size == 0x40u); /* PAK entries are sector-aligned */
        CHECK(base_part.size >= sizeof(tiny));
        CHECK(memcmp((const unsigned char *)composed_pak + base_part.offset, tiny, sizeof(tiny)) == 0);
        CHECK(PortPak_GetEntry(composed_pak, composed_pak_size, &composed_info.pak,
                               PORT_ZW_MODEL_MESH_PART, &mesh_part));
        CHECK(mesh_part.size == ((sizeof(mesh) + 0x3fu) & ~(size_t)0x3fu));
        CHECK(mesh_part.size >= sizeof(mesh));
        CHECK(memcmp((const unsigned char *)composed_pak + mesh_part.offset, mesh, sizeof(mesh)) == 0);
        CHECK(PortPak_GetEntry(composed_pak, composed_pak_size, &composed_info.pak,
                               PORT_ZW_MODEL_TEXTURE_PART, &texture_part));
        CHECK(texture_part.size == sizeof(texture_table));
        CHECK(memcmp((const unsigned char *)composed_pak + texture_part.offset,
                     texture_table, sizeof(texture_table)) == 0);
    }
    {
        unsigned char chain_override[PORT_ZW_CHAIN_PARAM_SIZE];
        void *with_chains = NULL;
        size_t with_chains_size = 0u;
        PortZwPakInfo with_chains_info;
        PortPakEntryInfo chain_entry;
        memcpy(chain_override, chain_table, sizeof(chain_override));
        chain_override[0x2f8u] = 0x7au; /* distinguish the override from the base PAK */
        CHECK(PortZwPak_BuildComposedModelWithChains(
            pak, pak_size, mesh, sizeof(mesh), texture_table, sizeof(texture_table),
            chain_override, sizeof(chain_override), &with_chains, &with_chains_size));
        CHECK(PortZwPak_InspectModel(with_chains, with_chains_size, &with_chains_info));
        CHECK(PortPak_GetEntry(with_chains, with_chains_size, &with_chains_info.pak,
                               PORT_ZW_MODEL_CHAIN_PART, &chain_entry));
        CHECK(chain_entry.size == ((sizeof(chain_override) + 0x3fu) & ~(size_t)0x3fu));
        CHECK(chain_entry.size >= sizeof(chain_override));
        CHECK(((const unsigned char *)with_chains)[chain_entry.offset + 0x2f8u] == 0x7au);
        free(with_chains);
    }
    free(composed_pak);
    composed_pak = NULL;
    composed_pak_size = 0u;
    CHECK(!PortZwPak_BuildComposedModel(pak, pak_size, mesh, sizeof(mesh),
                                        NULL, 0u, &composed_pak, &composed_pak_size));
    CHECK(composed_pak == NULL && composed_pak_size == 0u);
    put_le32(mesh + 0xf8u + 34u * 4u, 0u);
    CHECK(!PortZwModel_InspectMesh(mesh, sizeof(mesh), &model_info));
    put_le32(mesh + 0xf8u + 34u * 4u, PORT_ZW_MODEL_VIF_END);
    put_le32(mesh + 0xf0u, 0x50000009u); /* no DMA END tag */
    CHECK(!PortZwModel_InspectMesh(mesh, sizeof(mesh), &model_info));
    put_le32(mesh + 0xf0u, 0x60000009u);
    CHECK(PortZwModel_InspectMesh(mesh, sizeof(mesh), &model_info));
    {
        PortPakEntryInfo model_part, texture_part, chain_part;
        unsigned char *pak_bytes = (unsigned char *)pak;
        CHECK(PortPak_GetEntry(pak, pak_size, &info.pak, PORT_ZW_MODEL_MESH_PART, &model_part));
        CHECK(PortPak_GetEntry(pak, pak_size, &info.pak, PORT_ZW_MODEL_TEXTURE_PART, &texture_part));
        CHECK(PortPak_GetEntry(pak, pak_size, &info.pak, PORT_ZW_MODEL_CHAIN_PART, &chain_part));
        CHECK(PortZwPak_ValidateNativeModel(pak, pak_size, &model_info, &texture_info, &chain_info));
        pak_bytes[model_part.offset + 0x4fu] = 3u;
        CHECK(!PortZwPak_ValidateNativeTextureBinding(pak, pak_size));
        pak_bytes[model_part.offset + 0x4fu] = 2u;
        pak_bytes[model_part.offset + 0x54u] = 0u; /* no skipped entry: entry 1 lacks a CLUT */
        CHECK(!PortZwPak_ValidateNativeTextureBinding(pak, pak_size));
        pak_bytes[model_part.offset + 0x54u] = 1u;
        pak_bytes[texture_part.offset + 0x4cu] = 0x10u; /* alpha slot 16 would overrun the native 16-byte table */
        CHECK(!PortZwPak_ValidateNativeTextureBinding(pak, pak_size));
        pak_bytes[texture_part.offset + 0x4cu] = 0u;
        CHECK(PortZwPak_ValidateNativeTextureBinding(pak, pak_size));
        put_le32(pak_bytes + model_part.offset + 0x0cu, 0x80000000u); /* already-bound model skips TEX0 rebasing */
        CHECK(!PortZwPak_ValidateNativeTextureBinding(pak, pak_size));
        put_le32(pak_bytes + model_part.offset + 0x0cu, 0u);
        CHECK(PortZwPak_ValidateNativeTextureBinding(pak, pak_size));
        pak_bytes[model_part.offset + 0x90u + 0x0au] = 1u; /* no root: native pose update dereferences NULL */
        CHECK(!PortZwPak_ValidateNativeModel(pak, pak_size, &model_info, &texture_info, &chain_info));
        pak_bytes[model_part.offset + 0x90u + 0x0au] = 0u;
        CHECK(PortZwPak_ValidateNativeModel(pak, pak_size, &model_info, &texture_info, &chain_info));
        pak_bytes[model_part.offset + 0x90u + 0x0au] = 1u;
        pak_bytes[model_part.offset + 0x190u + 0x0au] = 0u; /* root exists, but not as the first skeleton record */
        pak_bytes[chain_part.offset] = 0xffu; /* disable chain A so this isolates root ordering */
        CHECK(!PortZwPak_ValidateNativeModel(pak, pak_size, &model_info, &texture_info, &chain_info));
        pak_bytes[model_part.offset + 0x90u + 0x0au] = 0u;
        pak_bytes[model_part.offset + 0x190u + 0x0au] = 0x47u;
        pak_bytes[chain_part.offset] = 0x47u;
        CHECK(PortZwPak_ValidateNativeModel(pak, pak_size, &model_info, &texture_info, &chain_info));
        put_le32(pak_bytes + model_part.offset + 0xf8u + 5u * 4u, 0x9999u);
        CHECK(!PortZwPak_ValidateNativeModel(pak, pak_size, &model_info, &texture_info, &chain_info));
        put_le32(pak_bytes + model_part.offset + 0xf8u + 5u * 4u, 0x1234u);
        pak_bytes[chain_part.offset] = 0x49u; /* a valid ID, but no corresponding mesh/hierarchy record */
        CHECK(!PortZwPak_ValidateNativeModel(pak, pak_size, &model_info, &texture_info, &chain_info));
        pak_bytes[chain_part.offset] = 0x47u;
        put_le32(pak_bytes + model_part.offset + 0x370u, 3u); /* seam triangle index outside vtxCount */
        CHECK(!PortZwPak_ValidateNativeModel(pak, pak_size, &model_info, &texture_info, &chain_info));
        put_le32(pak_bytes + model_part.offset + 0x370u, 0u);
        put_le32(pak_bytes + model_part.offset + 0x220u + 0x1cu, 0x47u); /* seam cannot use chain nodes */
        CHECK(!PortZwPak_ValidateNativeModel(pak, pak_size, &model_info, &texture_info, &chain_info));
        put_le32(pak_bytes + model_part.offset + 0x220u + 0x1cu, 0u);
        CHECK(PortZwPak_ValidateNativeModel(pak, pak_size, &model_info, &texture_info, &chain_info));
        put_le64(pak_bytes + model_part.offset + 0x380u, ((uint64_t)1u << 37) | 0x9999u);
        CHECK(!PortZwPak_ValidateNativeModel(pak, pak_size, &model_info, &texture_info, &chain_info));
        put_le64(pak_bytes + model_part.offset + 0x380u, ((uint64_t)1u << 37) | 0x1234u);
        put_le64(pak_bytes + model_part.offset + 0x388u, (uint64_t)0x56u << 37);
        CHECK(!PortZwPak_ValidateNativeModel(pak, pak_size, &model_info, &texture_info, &chain_info));
        put_le64(pak_bytes + model_part.offset + 0x388u, (uint64_t)0x55u << 37);
        CHECK(PortZwPak_ValidateNativeModel(pak, pak_size, &model_info, &texture_info, &chain_info));
        /* The native node table and unsigned chain link must preserve the top Z Warriors ID (0xA1). */
        pak_bytes[model_part.offset + 0x190u + 0x0au] = 0xa1u;
        chain_table[0] = 0xa1u;
        pak_bytes[chain_part.offset] = 0xa1u;
        CHECK(PortZwPak_ValidateNativeModel(pak, pak_size, &model_info, &texture_info, &chain_info));
        pak_bytes[model_part.offset + 0x190u + 0x0au] = 0x47u;
        chain_table[0] = 0x47u;
        pak_bytes[chain_part.offset] = 0x47u;
        pak_bytes[model_part.offset + 0x1d0u + 0x0au] = 0x47u; /* duplicate chain-node IDs are invalid */
        CHECK(!PortZwPak_ValidateNativeModel(pak, pak_size, &model_info, &texture_info, &chain_info));
        pak_bytes[model_part.offset + 0x1d0u + 0x0au] = 0x48u;
        CHECK(PortZwPak_ValidateNativeModel(pak, pak_size, &model_info, &texture_info, &chain_info));
        pak_bytes[model_part.offset + 0x1d0u + 0x0au] = 0u; /* ordinary mesh records may share the root node */
        chain_table[0x2f0u] = 0xffu;
        pak_bytes[chain_part.offset + 0x2f0u] = 0xffu; /* deactivate the chain node moved off 0x48 */
        CHECK(PortZwPak_ValidateNativeModel(pak, pak_size, &model_info, &texture_info, &chain_info));
        pak_bytes[model_part.offset + 0x1d0u + 0x0au] = 0x48u;
        chain_table[0x2f0u] = 0x48u;
        pak_bytes[chain_part.offset + 0x2f0u] = 0x48u;
        CHECK(PortZwPak_ValidateNativeModel(pak, pak_size, &model_info, &texture_info, &chain_info));
        chain_table[1] = 0x47u; /* duplicate type-A node slot */
        pak_bytes[chain_part.offset + 1u] = 0x47u;
        CHECK(!PortZwPak_ValidateNativeModel(pak, pak_size, &model_info, &texture_info, &chain_info));
        chain_table[1] = 0xffu;
        pak_bytes[chain_part.offset + 1u] = 0xffu;
        chain_table[0x2f0u] = 0x47u; /* a node cannot be configured as both A and B */
        pak_bytes[chain_part.offset + 0x2f0u] = 0x47u;
        CHECK(!PortZwPak_ValidateNativeModel(pak, pak_size, &model_info, &texture_info, &chain_info));
        chain_table[0x2f0u] = 0x48u;
        pak_bytes[chain_part.offset + 0x2f0u] = 0x48u;
        CHECK(PortZwPak_ValidateNativeModel(pak, pak_size, &model_info, &texture_info, &chain_info));

        /* BObjChainB_Build stores the hierarchy in ids[32], with the root at index 1. */
        memset(deep_mesh, 0, sizeof(deep_mesh));
        put_le32(deep_mesh, 0x6c646d70u);
        put_le32(deep_mesh + 0x6cu, 0x90u);
        for (i = 0; i < 32u; ++i) {
            unsigned char *record = deep_mesh + 0x90u + (size_t)i * 0x60u;
            put_le32(record, 0x60u);
            put_le16(record + 4u, 0u);
            put_le16(record + 6u, i == 31u ? 1u : 0u);
            put_le16(record + 0x0au, (uint16_t)i);
        }
        chain_table[0] = 0xffu;
        chain_table[0x2f0u] = 0xffu;
        parts[2].bytes = deep_mesh;
        parts[2].size = sizeof(deep_mesh);
        CHECK(PortZwPak_BuildModel(parts, &deep_pak, &deep_pak_size));
        CHECK(PortZwPak_InspectModel(deep_pak, deep_pak_size, &info));
        CHECK(PortZwPak_InspectMeshPart(deep_pak, deep_pak_size, &model_info));
        CHECK(model_info.record_count == 32u && model_info.records[31].depth == 31u);
        CHECK(!PortZwPak_ValidateNativeModel(deep_pak, deep_pak_size, &model_info, &texture_info, &chain_info));
        free(deep_pak);
        deep_pak = NULL;
        parts[2].bytes = mesh;
        parts[2].size = sizeof(mesh);
        chain_table[0] = 0x47u;
        chain_table[0x2f0u] = 0x48u;
    }
    {
        unsigned char body_chain[PORT_ZW_CHAIN_PARAM_SIZE] = {0};
        unsigned char donor_chain[PORT_ZW_CHAIN_PARAM_SIZE] = {0};
        PortZwChainSource chain_sources[2];
        PortZwChainBinding bindings[3];
        void *merged_chain = NULL;
        size_t merged_chain_size = 0u;
        PortZwChainInfo merged_info;

        body_chain[0] = 0x47u; /* replaced body-owned hair strand */
        body_chain[1] = 0x48u; /* retained body-owned accessory */
        body_chain[0x2f0u] = 0x4au; /* replaced body-owned B-family chain */
        donor_chain[0] = 0x49u;
        donor_chain[0x2f0u] = 0x51u;
        donor_chain[0x2f8u] = 0x61u;
        put_le_float(donor_chain + 0x300u, 2.5f);
        put_le_float(donor_chain + 0x320u, 3.5f);
        donor_chain[0x340u] = 0x62u;
        donor_chain[0x348u] = 0x63u;
        put_le_float(donor_chain + 0x10u, 1.25f);
        donor_chain[0x0d0u] = 0x5au;
        chain_sources[0].bytes = body_chain;
        chain_sources[0].size = sizeof(body_chain);
        chain_sources[1].bytes = donor_chain;
        chain_sources[1].size = sizeof(donor_chain);
        bindings[0].output_node = 0x48u;
        bindings[0].source_origin = 0;
        bindings[0].source_node = 0x48u;
        bindings[0].reserved = 0u;
        bindings[1].output_node = 0x50u;
        bindings[1].source_origin = 1;
        bindings[1].source_node = 0x49u;
        bindings[1].reserved = 0u;
        bindings[2].output_node = 0x52u;
        bindings[2].source_origin = 1;
        bindings[2].source_node = 0x51u;
        bindings[2].reserved = 0u;
        CHECK(PortZwChain_BuildComposed(body_chain, sizeof(body_chain),
                                        chain_sources, 2u, 0u,
                                        bindings, 3u,
                                        &merged_chain, &merged_chain_size));
        CHECK(merged_chain_size == sizeof(body_chain));
        CHECK(PortZwChain_Inspect(merged_chain, merged_chain_size, &merged_info));
        CHECK(merged_info.node_a[0] == 0x50u && merged_info.node_a[1] == 0x48u);
        CHECK(merged_info.active_a == 2u && merged_info.active_b == 1u);
        CHECK(merged_info.node_b[0] == 0x52u);
        CHECK(memcmp((unsigned char *)merged_chain + 0x10u, donor_chain + 0x10u, 4u) == 0);
        CHECK(((unsigned char *)merged_chain)[0x14u] == 0u);
        CHECK(((unsigned char *)merged_chain)[0x0d0u] == 0x5au);
        CHECK(((unsigned char *)merged_chain)[0x2f8u] == 0x61u);
        CHECK(memcmp((unsigned char *)merged_chain + 0x300u, donor_chain + 0x300u, 4u) == 0);
        CHECK(((unsigned char *)merged_chain)[0x340u] == 0x62u);
        CHECK(((unsigned char *)merged_chain)[0x348u] == 0x63u);
        free(merged_chain);
        merged_chain = NULL;
        bindings[1].output_node = bindings[0].output_node;
        CHECK(!PortZwChain_BuildComposed(body_chain, sizeof(body_chain),
                                         chain_sources, 2u, 0u,
                                         bindings, 3u,
                                         &merged_chain, &merged_chain_size));
        CHECK(merged_chain == NULL && merged_chain_size == 0u);
        bindings[0].output_node = 0x50u;
        bindings[0].source_origin = 1;
        bindings[0].source_node = 0x53u; /* referenced source node has no motion entry */
        CHECK(!PortZwChain_BuildComposed(body_chain, sizeof(body_chain),
                                         chain_sources, 2u, 0u,
                                         bindings, 1u,
                                         &merged_chain, &merged_chain_size));
        CHECK(merged_chain == NULL && merged_chain_size == 0u);
    }
    CHECK(PortZwChain_Inspect(chain_table, sizeof(chain_table), &chain_info));
    CHECK(chain_info.node_a[0] == 0x47u);
    CHECK(chain_info.active_a == 1u && chain_info.active_b == 1u);
    CHECK(chain_info.node_a[0] == 0x47u && chain_info.node_b[0] == 0x48u);
    chain_table[1] = 0xa2u; /* node IDs outside the 162-node model domain are invalid */
    CHECK(!PortZwChain_Inspect(chain_table, sizeof(chain_table), &chain_info));
    chain_table[1] = 0xffu;
    CHECK(PortZwChain_Inspect(chain_table, sizeof(chain_table), &chain_info));
    CHECK(chain_info.active_a == 1u && chain_info.active_b == 1u);
    put_le32(chain_table + 0x10u, 0x7fc00000u); /* NaN in axisX */
    CHECK(!PortZwChain_Inspect(chain_table, sizeof(chain_table), &chain_info));
    put_le32(chain_table + 0x10u, 0u);
    CHECK(PortZwChain_Inspect(chain_table, sizeof(chain_table), &chain_info));
    CHECK(PortZwPak_InspectMeshPart(pak, pak_size, &model_info));
    CHECK(model_info.record_count == 3u);
    CHECK(model_info.records[0].node == PORT_ZW_MODEL_ROOT_NODE);
    CHECK(model_info.seams.offset == 0x210u);
    CHECK(model_info.seams.vertex_count == 3u && model_info.seams.triangle_count == 1u);
    CHECK(model_info.records[2].parent == 0);
    CHECK(model_info.batch_count == 1u);
    CHECK(model_info.vertex_count == 1u);
    CHECK(model_info.batches[0].record_index == 0u);
    CHECK(model_info.batches[0].vertex_offset == model_info.batches[0].offset + 88u);
    CHECK(model_info.batches[0].texture_key != 0u);
    CHECK(model_info.batches[0].texture_key == 0x00011234u);
    /* TEX0 uses a 64-bit GS key split across adjacent VIF words. */
    CHECK(model_info.batches[0].shading_ramp_key == 0x55u);
    CHECK(PortZwTexture_FindPicture(&texture_info, model_info.batches[0].texture_key, &resolved_entry));
    CHECK(resolved_entry == 0u);
    CHECK(PortZwTexture_FindRamp(&texture_info, model_info.batches[0].shading_ramp_key, &resolved_entry));
    CHECK(resolved_entry == 1u);
    CHECK(model_info.records[0].enabled == 1u);
    CHECK(model_info.records[0].pivot_a[0] == 0.0f);
    CHECK(model_info.records[0].bounds_radius == 0.0f);
    CHECK(PortZwModel_ReadBatchVertices(mesh, sizeof(mesh), &model_info, 0u,
                                        &decoded_vertex, 1u));
    CHECK(decoded_vertex.position[0] == 1.0f && decoded_vertex.position[1] == 2.0f &&
          decoded_vertex.position[2] == 3.0f);
    CHECK(decoded_vertex.weight > 0.74f && decoded_vertex.weight < 0.76f);
    CHECK(decoded_vertex.normal[1] == 1.0f);
    CHECK(decoded_vertex.uv[0] == 0.25f && decoded_vertex.uv[1] == 0.75f);
    CHECK(!PortZwModel_ReadBatchVertices(mesh, sizeof(mesh), &model_info, 0u,
                                         &decoded_vertex, 0u));

    make_mesh_header(mesh, sizeof(mesh), 0x90u);
    put_le32(mesh + 0x90u, 0x40u);
    mesh[0x90u + 6u] = 0u; /* not terminal */
    mesh[0x90u + 0x0au] = 1u;
    put_le32(mesh + 0xd0u, 0x40u);
    mesh[0xd0u + 4u] = 1u; /* pop to the root */
    mesh[0xd0u + 6u] = 0u;
    mesh[0xd0u + 0x0au] = 2u;
    put_le32(mesh + 0x110u, 0x40u);
    mesh[0x110u + 4u] = 1u;
    mesh[0x110u + 6u] = 1u; /* terminal */
    mesh[0x110u + 0x0au] = 3u;
    CHECK(PortZwModel_InspectMesh(mesh, sizeof(mesh), &model_info));
    CHECK(model_info.record_count == 3u);
    CHECK(model_info.records[0].parent == -1 && model_info.records[0].depth == 0u);
    CHECK(model_info.records[1].parent == 0 && model_info.records[1].depth == 1u);
    CHECK(model_info.records[2].parent == 0 && model_info.records[2].depth == 1u);
    /* Empty hierarchy records may be 0x40 bytes; an enabled mesh needs the native bounds at +0x40/+0x50. */
    put_le32(mesh + 0x90u + 8u, 1u);
    CHECK(!PortZwModel_InspectMesh(mesh, sizeof(mesh), &model_info));
    put_le32(mesh + 0x90u + 8u, 0u);
    mesh[0xd0u + 0x0au] = 0xffu;
    CHECK(!PortZwModel_InspectMesh(mesh, sizeof(mesh), &model_info));
    mesh[0xd0u + 0x0au] = 2u;
    put_le32(mesh + 0x110u, 0xffffffffu);
    CHECK(!PortZwModel_InspectMesh(mesh, sizeof(mesh), &model_info));


    {
        PortZwModelInfo strip_info;
        PortZwModelVertex strip_vertices[5];
        uint32_t strip_indices[9];
        size_t strip_count = 0;
        memset(&strip_info, 0, sizeof(strip_info));
        memset(strip_vertices, 0, sizeof(strip_vertices));
        strip_info.batch_count = 1u;
        strip_info.batches[0].vertex_count = 5u;
        strip_vertices[0].position[0] = 0.0f;
        strip_vertices[1].position[0] = 1.0f;
        strip_vertices[2].position[0] = 2.0f;
        strip_vertices[3].position[0] = 3.0f;
        strip_vertices[4].position[0] = 4.0f;
        CHECK(PortZwModel_ExpandBatchTriangles(&strip_info, 0u, strip_vertices, 5u,
                                               strip_indices, 9u, &strip_count));
        CHECK(strip_count == 9u);
        CHECK(strip_indices[0] == 0u && strip_indices[1] == 1u && strip_indices[2] == 2u);
        CHECK(strip_indices[3] == 2u && strip_indices[4] == 1u && strip_indices[5] == 3u);
        CHECK(strip_indices[6] == 2u && strip_indices[7] == 3u && strip_indices[8] == 4u);
        CHECK(!PortZwModel_ExpandBatchTriangles(&strip_info, 0u, strip_vertices, 5u,
                                                strip_indices, 8u, &strip_count));
        CHECK(strip_count == 0u);
        strip_vertices[2].position[0] = 1.0f; /* duplicate position: degenerate strip triangles */
        strip_vertices[3].position[0] = 1.0f;
        strip_vertices[3].position[1] = 1.0f;
        CHECK(PortZwModel_ExpandBatchTriangles(&strip_info, 0u, strip_vertices, 5u,
                                               strip_indices, 9u, &strip_count));
        CHECK(strip_count == 3u);
        CHECK(strip_indices[0] == 2u && strip_indices[1] == 3u && strip_indices[2] == 4u);
    }

    CHECK(PortZwPak_InspectModel(pak, pak_size, &info));
    CHECK(info.pak.entry_count == PORT_ZW_MODEL_PART_COUNT);
    for (i = 1; i < PORT_ZW_MODEL_PART_COUNT; ++i) {
        PortPakEntryInfo entry;
        CHECK(PortPak_GetEntry(pak, pak_size, &info.pak, i, &entry));
        CHECK((entry.offset & 0x3fu) == 0);
    }

    put_le32((unsigned char *)pak, PORT_ZW_MODEL_PART_COUNT - 1u);
    CHECK(!PortZwPak_InspectModel(pak, pak_size, &info));
    put_le32((unsigned char *)pak, PORT_ZW_MODEL_PART_COUNT);
    put_le32((unsigned char *)pak + 4u + 7u * 4u, 0x100u + 7u * 0x40u + 1u);
    CHECK(!PortZwPak_InspectModel(pak, pak_size, &info));

    free(deep_pak);
    free(composed_anim);
    free(composed_pak);
    free(pak);
    pak = NULL;
    parts[11].size = 1u;
    parts[11].bytes = NULL;
    CHECK(!PortZwPak_BuildModel(parts, &pak, &pak_size));
    CHECK(pak == NULL && pak_size == 0);

    puts("Z Warriors PAK tests passed");
    return 0;
}
