/*
 * Hacker Disassembler Engine 32 C (hde32)
 * Copyright (c) 2008-2009, Vyacheslav Patkov. All rights reserved.
 * SPDX-License-Identifier: BSD-2-Clause
 * See licenses/hde32.BSD-2-Clause.txt for the full license text.
 */
#include <string.h>
#include "hde32.h"

static int is_prefix(uint8_t b) {
    switch (b) {
    case 0xF0: case 0xF2: case 0xF3:
    case 0x2E: case 0x36: case 0x3E: case 0x26: case 0x64: case 0x65:
    case 0x66: case 0x67:
        return 1;
    default:
        return 0;
    }
}

static int has_modrm_1byte(uint8_t op) {
    if (op <= 0x3F) return (op & 0x07) <= 0x03;
    if (op >= 0x40 && op <= 0x5F) return 0;
    if (op >= 0x70 && op <= 0x7F) return 0;
    if (op >= 0x80 && op <= 0x8F) return 1;
    if (op >= 0x90 && op <= 0xBF) return 0;
    if (op >= 0xC0 && op <= 0xC7) return op == 0xC0 || op == 0xC1 || op >= 0xC4;
    if (op >= 0xD0 && op <= 0xDF) return op != 0xD4 && op != 0xD5 && op != 0xD6 && op != 0xD7;
    if (op >= 0xE0 && op <= 0xF5) return 0;
    if (op == 0xF6 || op == 0xF7 || op == 0xFE || op == 0xFF) return 1;
    return op == 0x62 || op == 0x63 || op == 0x69 || op == 0x6B;
}

static int has_modrm_2byte(uint8_t op2) {
    switch (op2) {
    case 0x05: case 0x06: case 0x07: case 0x08: case 0x09: case 0x0B:
    case 0x0E: case 0x30: case 0x31: case 0x32: case 0x33: case 0x34:
    case 0x35: case 0x37: case 0x77: case 0xA0: case 0xA1: case 0xA2:
    case 0xA8: case 0xA9: case 0xAA:
        return 0;
    default:
        if (op2 >= 0x80 && op2 <= 0x8F) return 0;
        if (op2 >= 0xC8 && op2 <= 0xCF) return 0;
        return 1;
    }
}

static unsigned int imm_bytes_1byte(uint8_t op, uint8_t modrm_reg, int p66, int p67, int* is_rel) {
    *is_rel = 0;
    unsigned int word_size = p66 ? 2 : 4;
    if ((op & 0xC7) == 0x04) return 1;
    if ((op & 0xC7) == 0x05) return word_size;
    if (op >= 0x70 && op <= 0x7F) { *is_rel = 1; return 1; }
    if (op == 0x80 || op == 0x82 || op == 0x83) return 1;
    if (op == 0x81) return word_size;
    if (op == 0x68 || op == 0x69) return word_size;
    if (op == 0x6A || op == 0x6B) return 1;
    if (op >= 0xA0 && op <= 0xA3) return p67 ? 2 : 4;
    if (op == 0xA8) return 1;
    if (op == 0xA9) return word_size;
    if (op >= 0xB0 && op <= 0xB7) return 1;
    if (op >= 0xB8 && op <= 0xBF) return word_size;
    if (op == 0xC0 || op == 0xC1 || op == 0xC6) return 1;
    if (op == 0xC7) return word_size;
    if (op == 0xC2 || op == 0xCA) return 2;
    if (op == 0xC8) return 3;
    if (op == 0xCD || op == 0xD4 || op == 0xD5) return 1;
    if (op >= 0xE0 && op <= 0xE3) { *is_rel = 1; return 1; }
    if (op >= 0xE4 && op <= 0xE7) return 1;
    if (op == 0xEB) { *is_rel = 1; return 1; }
    if (op == 0xE8 || op == 0xE9) { *is_rel = 1; return word_size; }
    if (op == 0x9A || op == 0xEA) return word_size + 2;
    if (op == 0xF6) return (modrm_reg == 0 || modrm_reg == 1) ? 1 : 0;
    if (op == 0xF7) return (modrm_reg == 0 || modrm_reg == 1) ? word_size : 0;
    return 0;
}

static unsigned int imm_bytes_2byte(uint8_t op2, int p66, int* is_rel) {
    *is_rel = 0;
    unsigned int word_size = p66 ? 2 : 4;
    if (op2 >= 0x80 && op2 <= 0x8F) { *is_rel = 1; return word_size; }
    if (op2 == 0x70 || op2 == 0x71 || op2 == 0x72 || op2 == 0x73 ||
        op2 == 0xA4 || op2 == 0xAC || op2 == 0xBA || op2 == 0xC2 ||
        op2 == 0xC4 || op2 == 0xC5 || op2 == 0xC6) {
        return 1;
    }
    return 0;
}

unsigned int hde32_disasm(const void* code, hde32s* hs) {
    const uint8_t* p = (const uint8_t*)code;
    const uint8_t* start = p;
    memset(hs, 0, sizeof(*hs));

    while ((p - start) < 14 && is_prefix(*p)) {
        uint8_t b = *p++;
        switch (b) {
        case 0xF0: hs->p_lock = b; hs->flags |= F_PREFIX_LOCK; break;
        case 0xF2: hs->p_rep = b; hs->flags |= F_PREFIX_REPNZ; break;
        case 0xF3: hs->p_rep = b; hs->flags |= F_PREFIX_REP; break;
        case 0x66: hs->p_66 = b; hs->flags |= F_PREFIX_66; break;
        case 0x67: hs->p_67 = b; hs->flags |= F_PREFIX_67; break;
        default:   hs->p_seg = b; hs->flags |= F_PREFIX_SEG; break;
        }
    }

    hs->opcode = *p++;
    int two_byte = 0;
    int three_byte_3a = 0;
    if (hs->opcode == 0x0F) {
        two_byte = 1;
        hs->opcode2 = *p++;
        if (hs->opcode2 == 0x38 || hs->opcode2 == 0x3A) {
            three_byte_3a = (hs->opcode2 == 0x3A);
            p++;
        }
    }

    int need_modrm = two_byte ? has_modrm_2byte(hs->opcode2) : has_modrm_1byte(hs->opcode);
    if (need_modrm) {
        hs->flags |= F_MODRM;
        hs->modrm = *p++;
        hs->modrm_mod = hs->modrm >> 6;
        hs->modrm_reg = (hs->modrm >> 3) & 0x07;
        hs->modrm_rm = hs->modrm & 0x07;

        unsigned int disp_bytes = 0;
        if (hs->p_67) {
            if (hs->modrm_mod == 0 && hs->modrm_rm == 6) disp_bytes = 2;
            else if (hs->modrm_mod == 1) disp_bytes = 1;
            else if (hs->modrm_mod == 2) disp_bytes = 2;
        } else {
            if (hs->modrm_mod != 3 && hs->modrm_rm == 4) {
                hs->flags |= F_SIB;
                hs->sib = *p++;
                hs->sib_scale = hs->sib >> 6;
                hs->sib_index = (hs->sib >> 3) & 0x07;
                hs->sib_base = hs->sib & 0x07;
            }
            if (hs->modrm_mod == 0) {
                if (hs->modrm_rm == 5 || (hs->modrm_rm == 4 && hs->sib_base == 5)) disp_bytes = 4;
            } else if (hs->modrm_mod == 1) {
                disp_bytes = 1;
            } else if (hs->modrm_mod == 2) {
                disp_bytes = 4;
            }
        }

        if (disp_bytes == 1) { hs->flags |= F_DISP8; hs->disp.disp8 = *p; }
        else if (disp_bytes == 2) { hs->flags |= F_DISP16; memcpy(&hs->disp.disp16, p, 2); }
        else if (disp_bytes == 4) { hs->flags |= F_DISP32; memcpy(&hs->disp.disp32, p, 4); }
        p += disp_bytes;
    }

    int is_rel = 0;
    unsigned int imm_bytes = 0;
    if (three_byte_3a) {
        imm_bytes = 1;
    } else if (two_byte) {
        imm_bytes = imm_bytes_2byte(hs->opcode2, hs->p_66 != 0, &is_rel);
    } else {
        imm_bytes = imm_bytes_1byte(hs->opcode, hs->modrm_reg, hs->p_66 != 0, hs->p_67 != 0, &is_rel);
    }
    if (imm_bytes > 0) {
        if (imm_bytes == 1) hs->flags |= F_IMM8;
        else if (imm_bytes == 2) hs->flags |= F_IMM16;
        else if (imm_bytes >= 4) hs->flags |= F_IMM32;
        if (is_rel) hs->flags |= F_RELATIVE;
        memcpy(&hs->imm.imm32, p, imm_bytes <= 4 ? imm_bytes : 4);
        p += imm_bytes;
    }

    hs->len = (uint8_t)(p - start);
    if (hs->len == 0 || hs->len > 15) {
        hs->flags |= F_ERROR;
    }
    return hs->len;
}
