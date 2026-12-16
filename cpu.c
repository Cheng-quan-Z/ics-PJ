#include "cpu_common.h"

// 指令是否带有寄存器字节
static int need_regids(int icode)
{
    switch (icode) {
    case I_RRMOVQ: case I_IRMOVQ: case I_RMMOVQ: case I_MRMOVQ:
    case I_ALU: case I_PUSHQ: case I_POPQ:
        return 1;
    default:
        return 0;
    }
}

// 指令是否带有 8 字节常数 valC
static int need_valC(int icode)
{
    switch (icode) {
    case I_IRMOVQ: case I_RMMOVQ: case I_MRMOVQ: case I_JMP: case I_CALL:
        return 1;
    default:
        return 0;
    }
}

// 校验 icode/ifun 组合是否合法
static int valid_instr(int icode, int ifun)
{
    switch (icode) {
    case I_HALT: case I_NOP: case I_IRMOVQ: case I_RMMOVQ: case I_MRMOVQ:
    case I_CALL: case I_RET: case I_PUSHQ: case I_POPQ:
        return ifun == 0;
    case I_RRMOVQ: case I_JMP:
        return ifun >= 0 && ifun <= 6;
    case I_ALU:
        return ifun >= 0 && ifun <= 3;
    default:
        return 0;
    }
}

// 校验寄存器字节：哪些字段必须是真实寄存器、哪些必须为 RNONE
static int valid_regs(int icode, int rA, int rB)
{
    switch (icode) {
    case I_RRMOVQ: case I_ALU:
        return rA != RNONE && rB != RNONE;
    case I_IRMOVQ:
        return rA == RNONE && rB != RNONE;
    case I_RMMOVQ: case I_MRMOVQ:
        return rA != RNONE;  // rB 为 RNONE 时表示无基址寄存器
    case I_PUSHQ: case I_POPQ:
        return rA != RNONE && rB == RNONE;
    default:
        return 1;
    }
}

// 取指：从内存读出一条指令
void fetch(CPU *cpu)
{
    uint64_t byte0 = read_mem(cpu, cpu->pc, 1);
    if (cpu->stat != AOK) return;
    cpu->icode = (int)(byte0 >> 4);
    cpu->ifun = (int)(byte0 & 15);
    cpu->rA = cpu->rB = RNONE;
    cpu->valC = 0;

    if (!valid_instr(cpu->icode, cpu->ifun)) {
        cpu->stat = INS;
        return;
    }
    if (cpu->icode == I_HALT) {
        cpu->valP = cpu->pc + 1;
        cpu->stat = HLT;
        return;
    }

    uint64_t addr = cpu->pc + 1;
    if (need_regids(cpu->icode)) {
        uint64_t regs = read_mem(cpu, addr, 1);
        if (cpu->stat != AOK) return;
        cpu->rA = (int)(regs >> 4);
        cpu->rB = (int)(regs & 15);
        if (!valid_regs(cpu->icode, cpu->rA, cpu->rB)) {
            cpu->stat = INS;
            return;
        }
        addr += 1;
    }
    if (need_valC(cpu->icode)) {
        cpu->valC = read_mem(cpu, addr, 8);
        if (cpu->stat != AOK) return;
        addr += 8;
    }
    cpu->valP = addr;
}

// 译码：读出要用的寄存器
void decode(CPU *cpu)
{
    int srcA = RNONE, srcB = RNONE;
    switch (cpu->icode) {
    case I_RRMOVQ: case I_RMMOVQ: case I_ALU: case I_PUSHQ:
        srcA = cpu->rA;
        break;
    case I_POPQ: case I_RET:
        srcA = RSP;
        break;
    default:
        break;
    }
    switch (cpu->icode) {
    case I_RMMOVQ: case I_MRMOVQ: case I_ALU:
        srcB = cpu->rB;
        break;
    case I_PUSHQ: case I_POPQ: case I_CALL: case I_RET:
        srcB = RSP;
        break;
    default:
        break;
    }
    cpu->valA = srcA == RNONE ? 0 : cpu->reg[srcA];
    cpu->valB = srcB == RNONE ? 0 : cpu->reg[srcB];
}

// 执行：计算
void execute(CPU *cpu)
{
    uint64_t a = cpu->valA, b = cpu->valB;
    cpu->valE = 0;
    cpu->cnd = 0;
    switch (cpu->icode) {
    case I_RRMOVQ:
        cpu->valE = a;
        cpu->cnd = check_cond(cpu, cpu->ifun);
        break;
    case I_IRMOVQ:
        cpu->valE = cpu->valC;
        break;
    case I_RMMOVQ: case I_MRMOVQ:
        cpu->valE = b + cpu->valC;
        break;
    case I_ALU: {
        uint64_t r;
        switch (cpu->ifun) {
        case 0: r = b + a; break;
        case 1: r = b - a; break;
        case 2: r = b & a; break;
        default: r = b ^ a; break;
        }
        cpu->valE = r;
        cpu->zf = r == 0;
        cpu->sf = (int)(r >> 63);
        int sa = (int)(a >> 63), sb = (int)(b >> 63), sr = (int)(r >> 63);
        if (cpu->ifun == 0){
            cpu->of = sa == sb && sr != sb;      // b + a
        }
        else if (cpu->ifun == 1) {
            cpu->of = sa != sb && sr != sb;      // b - a
        }
        else {
            cpu->of = 0;
        }
        break;
    }
    case I_JMP:
        cpu->cnd = check_cond(cpu, cpu->ifun);
        break;
    case I_CALL: case I_PUSHQ:
        cpu->valE = b - 8;
        break;
    case I_RET: case I_POPQ:
        cpu->valE = b + 8;
        break;
    default:
        break;
    }
}

// 访存：读或写内存
void memory_stage(CPU *cpu)
{
    cpu->valM = 0;
    switch (cpu->icode) {
    case I_RMMOVQ: case I_PUSHQ:
        write_mem(cpu, cpu->valE, 8, cpu->valA);
        break;
    case I_CALL:
        write_mem(cpu, cpu->valE, 8, cpu->valP);
        break;
    case I_MRMOVQ:
        cpu->valM = read_mem(cpu, cpu->valE, 8);
        break;
    case I_POPQ: case I_RET:
        cpu->valM = read_mem(cpu, cpu->valA, 8);
        break;
    default:
        break;
    }
}

// 写回：结果存进寄存器
void write_back(CPU *cpu)
{
    int dstE = RNONE, dstM = RNONE;
    switch (cpu->icode) {
    case I_RRMOVQ:
        if (cpu->cnd) dstE = cpu->rB;
        break;
    case I_IRMOVQ: case I_ALU:
        dstE = cpu->rB;
        break;
    case I_PUSHQ: case I_POPQ: case I_CALL: case I_RET:
        dstE = RSP;
        break;
    default:
        break;
    }
    switch (cpu->icode) {
    case I_MRMOVQ: case I_POPQ:
        dstM = cpu->rA;
        break;
    default:
        break;
    }
    // 先写 dstE 再写 dstM，使 popq %rsp 时 valM 覆盖 valE
    if (dstE != RNONE) cpu->reg[dstE] = cpu->valE;
    if (dstM != RNONE) cpu->reg[dstM] = cpu->valM;
}

// 更新 PC：决定下一条指令是谁
void update_pc(CPU *cpu)
{
    switch (cpu->icode) {
    case I_CALL:
        cpu->pc = cpu->valC;
        break;
    case I_JMP:
        cpu->pc = cpu->cnd ? cpu->valC : cpu->valP;
        break;
    case I_RET:
        cpu->pc = cpu->valM;
        break;
    default:
        cpu->pc = cpu->valP;
        break;
    }
}
