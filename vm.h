#ifndef VM_H
#define VM_H

#include <stdint.h>
#include <stdio.h>

// 定义内存
#define MEMORY_MAX 65536
#define PC_START 0x3000

//寄存器
typedef enum {
    R_R0 = 0,
    R_R1,
    R_R2,
    R_R3,
    R_R4,
    R_R5,
    R_R6,
    R_R7,
    R_PC,       // pc
    R_COND,    // 条件标志寄存器
    R_COUNT
} reg_names;

//条件标志
typedef enum {
    FL_POS = 1 << 0,    // 正
    FL_ZRO = 1 << 1,    // 零
    FL_NEG = 1 << 2     // 负
} cond_flags;

// 操作码
typedef enum {
    OP_BR = 0,  // branch
    OP_ADD,     // add
    OP_LD,      // load
    OP_ST,      // store
    OP_JSR,     // jump register
    OP_AND,     // and
    OP_LDR,     // load register
    OP_STR,     // store register
    OP_RTI,     // 从中断返回  
    OP_NOT,     // not
    OP_LDI,     // load indirect
    OP_STI,     // store indirect
    OP_JMP,     // jump
    OP_RES,     // 保留
    OP_LEA,     // load effective address
    OP_TRAP     // trap
} op_codes;

// Trap
typedef enum {
    TRAP_GETC = 0x20,   // get character from keyboard
    TRAP_OUT = 0x21,    // output a character
    TRAP_PUTS = 0x22,   // output a word string
    TRAP_IN = 0x23,     // input a string
    TRAP_PUTSP = 0x24,  // output a byte string
    TRAP_HALT = 0x25    // halt the program
} trap_codes;

// 全局变量
extern uint16_t memory[MEMORY_MAX];
extern uint16_t reg[R_COUNT];

//函数声明
uint16_t sign_extend(uint16_t x, int bit_count);
void update_flags(uint16_t r);
uint16_t mem_read(uint16_t address);
void mem_write(uint16_t address, uint16_t val);
void read_image_file(FILE *file);
int read_image(char *image_path);
void disable_input_buffering(void);
void restore_input_buffering(void);
int run_vm(void);

#endif