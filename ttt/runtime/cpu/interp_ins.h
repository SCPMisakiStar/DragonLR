#pragma once
// Instruccion MIPS predecodificada (ruta rapida del interprete y entrada del JIT).
#include <stdint.h>

enum : uint8_t {
    K_UNDEC = 0, K_SLOW, K_NOP,
    K_SLL, K_SRL, K_ROTR, K_SRA, K_SLLV, K_SRLV, K_ROTRV, K_SRAV, K_MOVZ, K_MOVN, K_MFHI, K_MTHI, K_MFLO, K_MTLO, K_CLZ, K_CLO,
    K_MULT, K_MULTU, K_DIV, K_DIVU, K_MADD, K_MADDU, K_MSUB, K_MSUBU,
    K_ADD, K_SUB, K_AND, K_OR, K_XOR, K_NOR, K_SLT, K_SLTU, K_MAX, K_MIN,
    K_ADDI, K_SLTI, K_SLTIU, K_ANDI, K_ORI, K_XORI, K_LUI,
    K_MFC1, K_CFC1, K_MTC1, K_CTC1, K_FCMP, K_FADD, K_FSUB, K_FMUL, K_FDIV, K_FSQRT, K_FABS, K_FMOV, K_FNEG,
    K_CVTR, K_CVTT, K_CVTC, K_CVTF, K_CVTN, K_CVTSW,
    K_EXT, K_INS, K_WSBH, K_WSBW, K_SEB, K_BITREV, K_SEH,
    K_LB, K_LH, K_LWL, K_LW, K_LBU, K_LHU, K_LWR, K_SB, K_SH, K_SWL, K_SW, K_SWR, K_LWC1, K_SWC1,
    K_VFPU,  // delega en psp_vfpu (imm = palabra de la instruccion)
    K_BEQ,   // desde aqui: saltos (imm = destino; st = "likely"; sa = sentido de BC1)
    K_BNE, K_BLEZ, K_BGTZ, K_BLTZ, K_BGEZ, K_BC1, K_J, K_JAL, K_JALR, K_JRRA,
};
struct Ins { uint8_t k, rs, rt, rd, sa, st; uint16_t pad; uint32_t imm, pc; };   // st: la escritura pasa por PSP_ST
