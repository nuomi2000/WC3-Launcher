#ifndef WC3_HDE32_H
#define WC3_HDE32_H

#include <stdint.h>

#define F_MODRM         0x00000001u
#define F_SIB           0x00000002u
#define F_IMM8          0x00000004u
#define F_IMM16         0x00000008u
#define F_IMM32         0x00000010u
#define F_DISP8         0x00000020u
#define F_DISP16        0x00000040u
#define F_DISP32        0x00000080u
#define F_RELATIVE      0x00000100u
#define F_ERROR         0x00001000u
#define F_PREFIX_REPNZ  0x01000000u
#define F_PREFIX_REP    0x02000000u
#define F_PREFIX_66     0x04000000u
#define F_PREFIX_67     0x08000000u
#define F_PREFIX_LOCK   0x10000000u
#define F_PREFIX_SEG    0x20000000u

typedef struct {
    uint8_t len;
    uint8_t p_rep;
    uint8_t p_lock;
    uint8_t p_seg;
    uint8_t p_66;
    uint8_t p_67;
    uint8_t opcode;
    uint8_t opcode2;
    uint8_t modrm;
    uint8_t modrm_mod;
    uint8_t modrm_reg;
    uint8_t modrm_rm;
    uint8_t sib;
    uint8_t sib_scale;
    uint8_t sib_index;
    uint8_t sib_base;
    union {
        uint8_t imm8;
        uint16_t imm16;
        uint32_t imm32;
    } imm;
    union {
        uint8_t disp8;
        uint16_t disp16;
        uint32_t disp32;
    } disp;
    uint32_t flags;
} hde32s;

#ifdef __cplusplus
extern "C" {
#endif

unsigned int hde32_disasm(const void* code, hde32s* hs);

#ifdef __cplusplus
}
#endif

#endif
