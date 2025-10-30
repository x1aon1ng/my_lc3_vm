#include "vm.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#ifdef _WIN32
#include <windows.h>
#include <conio.h>

HANDLE hStdin = INVALID_HANDLE_VALUE;
DWORD fdwMode, fdwOldMode;

void disable_input_buffering()
{
    hStdin = GetStdHandle(STD_INPUT_HANDLE);
    GetConsoleMode(hStdin, &fdwOldMode);
    fdwMode = fdwOldMode
            ^ ENABLE_ECHO_INPUT
            ^ ENABLE_LINE_INPUT
            ^ ENABLE_PROCESSED_INPUT;
    SetConsoleMode(hStdin, fdwMode);
    FlushConsoleInputBuffer(hStdin);
}

void restore_input_buffering()
{
    SetConsoleMode(hStdin, fdwOldMode);
}

#else 
#include <sys/time.h>
#include <sys/types.h>
#include <termios.h>

struct termios original_tio;

void disable_input_buffering()
{
    struct termios new_tio;
    tcgetattr(STDIN_FILENO, &original_tio);
    new_tio = original_tio;
    new_tio.c_lflag &= ~ICANON & ~ECHO;
    tcsetattr(STDIN_FILENO, TCSANOW, &new_tio);
}

void restore_input_buffering()
{
    tcsetattr(STDIN_FILENO, TCSANOW, &original_tio);
}

#endif

// 全局内存和寄存器
uint16_t memory[MEMORY_MAX];
uint16_t reg[R_COUNT];

/*
 * 符号拓展函数
 */
uint16_t sign_extend(uint16_t x, int bit_count){
    // 检查符号位（最高有效位）
    if((x >> (bit_count - 1)) & 1){
        // 如果符号位为1，则进行符号扩展
        // 将高位设置为1以保持负数的正确表示
        x |= (0xFFFF << bit_count);
    }
    return x;
}

/*
 * 更新标志位函数
 * 根据寄存器r中的值设置条件码寄存器R_COND的状态：
 * - 如果值为0，设置为零标志(FL_ZRO)
 * - 如果值的最高位为1(负数)，设置为负标志(FL_NEG)
 * - 否则设置为正标志(FL_POS)
 */
void update_flags(uint16_t r){ 
    if (reg[r] == 0){
        reg[R_COND] = FL_ZRO;
    }else if(reg[r] >> 15) {
        reg[R_COND] = FL_NEG;
    }else {
        reg[R_COND]  = FL_POS;
    }
}

/*
 * 读取内存函数
 */
uint16_t mem_read(uint16_t address){
    if (address >= MEMORY_MAX){
        perror("Out of memory");
        exit(1);
    }
    return memory[address];
}

/*
 * 写入内存函数
 */
void mem_write(uint16_t address, uint16_t val){ 
    if (address >= MEMORY_MAX){
        perror("Out of memory");
        exit(1);
    }
    memory[address] = val;
}

/*
 * 程序加载
 */

/*
 * 读取程序镜像文件到内存
 * 
 * 此函数负责将二进制程序文件加载到虚拟机的内存中。它执行以下操作：
 * 1. 从文件开头读取起始地址(origin)，这指定了程序在内存中的加载位置
 * 2. 对读取的地址进行字节序转换（大小端转换）
 * 3. 计算可读取的最大字节数，防止超出内存边界
 * 4. 从文件中读取程序数据到指定内存位置
 * 5. 对所有读取的数据进行字节序转换，确保在不同架构下的正确性
 * 
 * 参数:
 *   file - 指向已打开的程序镜像文件的文件指针
 */
void read_image_file(FILE *file){ 
    // 读取起始地址(origin)，指示程序应加载到内存的哪个位置
    uint16_t origin;
    fread(&origin, sizeof(origin), 1, file);
    origin = (origin << 8) | (origin >> 8); // 转换字节序(大小端转换)

    // 计算最大可读取的字数，避免超出内存范围
    uint16_t max_read = MEMORY_MAX - origin;
    uint16_t* p = memory + origin; // 指向内存中起始地址的位置
    size_t read = fread(p, sizeof(uint16_t), max_read, file); // 从文件读取数据到内存
    
    // 对所有读取的16位数据进行字节序转换
    while(read-- > 0){
        *p = (*p << 8) | (*p >> 8); // 交换高低字节
        p++; // 移动到下一个16位位置
    }
}

/*
 * 读取程序镜像文件
 * 
 * 此函数负责从指定的程序镜像文件中读取程序数据并加载到虚拟机的内存中。
 * 函数首先调用read_image_file()函数将程序数据加载到内存中，然后返回1表示成功。
 * 
 * 参数:
 *   image_path - 指向程序镜像文件的路径
 * 
 * 返回值:
 *   1 - 成功加载程序镜像文件
 */
int read_image(char *image_path){
    FILE* file = fopen(image_path, "rb");
    if(!file){
        perror("Could not open file");
        return 0;
    }
    read_image_file(file);
    fclose(file);
    return 1;
}

/*
 * 实现指令执行功能
 */

/*
 * ADD指令执行函数
 * 
 * 该函数实现LC-3计算机中的ADD指令功能，支持两种寻址模式：
 * 1. 寄存器模式：将两个寄存器的值相加
 * 2. 立即数模式：将寄存器值与立即数相加
 * 
 * 指令格式：
 * - 寄存器模式: 0001 DR SR1 0 00 SR2
 * - 立即数模式: 0001 DR SR1 1 imm5
 * 
 * 参数:
 *   instr - 16位的ADD指令编码
 * 
 * 执行过程:
 * 1. 解析指令获取目标寄存器r0、源寄存器r1和立即数标志位
 * 2. 根据标志位判断是寄存器模式还是立即数模式
 * 3. 执行相应加法运算并将结果存储到目标寄存器
 * 4. 更新条件码寄存器状态
 */
void execute_add(uint16_t instr){
    uint16_t r0 = (instr >> 9) & 0x7;
    uint16_t r1 = (instr >> 6) & 0x7;
    uint16_t imm_flag = (instr >> 5) & 0x1;
    
    if(imm_flag){
        uint16_t imm5 = sign_extend(instr & 0x1F, 5);
        reg[r0] = reg[r1] + imm5;
    } else {
        uint16_t r2 = instr & 0x7;
        reg[r0] = reg[r1] + reg[r2];
    }
    
    update_flags(r0);
}

/*
 * AND指令执行函数
 * 
 * 该函数实现LC-3计算机中的AND指令功能，支持两种寻址模式：
 * 1. 寄存器模式：将两个寄存器的值按位与
 * 2. 立即数模式：将寄存器值与立即数按位与
 * 
 * 指令格式：
 * - 寄存器模式: 0101 DR SR1 0 00 SR2
 * - 立即数模式: 0101 DR SR1 1 imm5
 * 
 * 参数:
 *   instr - 16位的AND指令编码
 * 
 * 执行过程:
 * 1. 解析指令获取目标寄存器r0、源寄存器r1和立即数标志位
 * 2. 根据标志位判断是寄存器模式还是立即数模式
 * 3. 执行相应按位与运算并将结果存储到目标寄存器
 * 4. 更新条件码寄存器状态
 */
void execute_and(uint16_t instr){
    uint16_t r0 = (instr >> 9) & 0x7;
    uint16_t r1 = (instr >> 6) & 0x7;
    uint16_t imm_flag = (instr >> 5) & 0x1;
    
    if(imm_flag){
        uint16_t imm5 = sign_extend(instr & 0x1F, 5);
        reg[r0] = reg[r1] & imm5;
    } else {
        uint16_t r2 = instr & 0x7;
        reg[r0] = reg[r1] & reg[r2];
    }
    
    update_flags(r0);
}

/*
 * NOT指令执行函数
 * 
 * 该函数实现LC-3计算机中的NOT指令功能，将给定寄存器的值按位取反并保存到目标寄存器中。
 * 
 * 指令格式：
 * - 1001 DR SR1 111111
 * 
 * 参数:
 *   instr - 16位的NOT指令编码
 * 
 * 执行过程:
 * 1. 解析指令获取目标寄存器r0和源寄存器r1
 * 2. 将源寄存器的值按位取反并保存到目标寄存器
 * 3. 更新条件码寄存器状态
 */
void execute_not(uint16_t instr){
    uint16_t r0 = (instr >> 9) & 0x7;
    uint16_t r1 = (instr >> 6) & 0x7;
    reg[r0] = ~reg[r1];
    update_flags(r0);
}

/*
 * LD指令执行函数
 * 
 * 该函数实现LC-3计算机中的LD（Load）指令功能，用于从内存中加载数据到寄存器。
 * 
 * 指令格式：
 * - 0010 DR PCOffset9
 * 
 * 参数:
 *   instr - 16位的LD指令编码
 * 
 * 执行过程:
 * 1. 解析指令获取目标寄存器r0和9位的偏移量
 * 2. 对偏移量进行符号扩展，将其转换为16位的地址偏移
 * 3. 计算实际内存地址：当前PC值 + 地址偏移
 * 4. 从计算出的内存地址中读取数据并存储到目标寄存器r0中
 * 5. 更新条件码寄存器状态
 */
void execute_ld(uint16_t instr){
    uint16_t r0 = (instr >> 9) & 0x7;
    uint16_t address = sign_extend(instr & 0x1FF, 9);
    reg[r0] = mem_read(reg[R_PC] + address);
    update_flags(r0);
}

/*
 * LDI指令执行函数
 * 
 * 该函数实现LC-3计算机中的LDI（Load Indirect）指令功能，用于间接加载内存数据到寄存器。
 * LDI指令首先计算一个地址，然后从该地址读取一个值作为另一个地址，最后从那个地址加载数据。
 * 
 * 指令格式：
 * - 1010 DR PCOffset9
 * 
 * 参数:
 *   instr - 16位的LDI指令编码
 * 
 * 执行过程:
 * 1. 解析指令获取目标寄存器r0和9位的偏移量
 * 2. 对偏移量进行符号扩展，将其转换为16位的地址偏移
 * 3. 计算间接地址：当前PC值 + 地址偏移，从该地址读取一个值作为实际地址
 * 4. 从实际地址中读取数据并存储到目标寄存器r0中
 * 5. 更新条件码寄存器状态
 */
void execute_ldi(uint16_t instr){
    uint16_t r0 = (instr >> 9) & 0x7;
    uint16_t address = sign_extend(instr & 0x1FF, 9);
    reg[r0] = mem_read(mem_read(reg[R_PC] + address));
    update_flags(r0);
}

/*
 * LDR指令执行函数
 * 
 * 该函数实现LC-3计算机中的LDR（Load Register）指令功能，用于从基址寄存器加上偏移量计算出的内存地址中加载数据到寄存器。
 * 
 * 指令格式：
 * - 0110 DR BaseR Offset6
 * 
 * 参数:
 *   instr - 16位的LDR指令编码
 * 
 * 执行过程:
 * 1. 解析指令获取目标寄存器r0、基址寄存器r1和6位的偏移量
 * 2. 对偏移量进行符号扩展，将其转换为16位的地址偏移
 * 3. 计算实际内存地址：基址寄存器r1的值 + 地址偏移
 * 4. 从计算出的内存地址中读取数据并存储到目标寄存器r0中
 * 5. 更新条件码寄存器状态
 */
void execute_ldr(uint16_t instr){
    uint16_t r0 = (instr >> 9) & 0x7;          // 目标寄存器
    uint16_t r1 = (instr >> 6) & 0x7;          // 基址寄存器
    uint16_t offset = sign_extend(instr & 0x3F, 6); // 6位偏移量，符号扩展为16位
    reg[r0] = mem_read(reg[r1] + offset);      // 从基址+偏移量的地址读取数据到目标寄存器
    update_flags(r0);                          // 更新条件码寄存器
}

/*
 * LEA指令执行函数
 * 
 * 该函数实现LC-3计算机中的LEA（Load Effective Address）指令功能，
 * 用于将计算出的有效地址加载到指定寄存器中，而不是从内存中加载数据。
 * 
 * 指令格式：
 * - 1110 DR PCOffset9
 * 
 * 参数:
 *   instr - 16位的LEA指令编码
 * 
 * 执行过程:
 * 1. 解析指令获取目标寄存器r0和9位的偏移量
 * 2. 对偏移量进行符号扩展，将其转换为16位的地址偏移
 * 3. 计算有效地址：当前PC值 + 地址偏移
 * 4. 将计算出的有效地址直接存储到目标寄存器r0中（不访问内存）
 * 5. 更新条件码寄存器状态
 */
void execute_lea(uint16_t instr){ 
    uint16_t r0 = (instr >> 9) & 0x7;
    uint16_t address = sign_extend(instr & 0x1FF, 9);
    reg[r0] = reg[R_PC] + address;
    update_flags(r0);
}

/*
 * ST指令执行函数
 * 
 * 该函数实现LC-3计算机中的ST（Store）指令功能，用于将寄存器的值存储到内存中。
 * 
 * 指令格式：
 * - 0011 SR PCOffset9
 * 
 * 参数:
 *   instr - 16位的ST指令编码
 * 
 * 执行过程:
 * 1. 解析指令获取源寄存器r0和9位的偏移量
 * 2. 对偏移量进行符号扩展，将其转换为16位的地址偏移
 * 3. 计算实际存储地址：当前PC值 + 地址偏移
 * 4. 将源寄存器的值存储到计算出的存储地址中
 */
void execute_st(uint16_t instr){ 
    uint16_t r0 = (instr >> 9) & 0x7;
    uint16_t offset = sign_extend(instr & 0x1FF, 9);
    mem_write(reg[R_PC] + offset, reg[r0]);
}

/*
 * STI指令执行函数
 * 
 * 该函数实现LC-3计算机中的STI（Store Indirect）指令功能，用于将寄存器的值间接存储到内存中。
 * STI指令首先计算一个地址，然后从该地址读取一个值作为另一个地址，最后将寄存器的值存储到那个地址。
 * 
 * 指令格式：
 * - 1011 SR PCOffset9
 * 
 * 参数:
 *   instr - 16位的STI指令编码
 * 
 * 执行过程:
 * 1. 解析指令获取源寄存器r0和9位的偏移量
 * 2. 对偏移量进行符号扩展，将其转换为16位的地址偏移
 * 3. 计算间接地址：当前PC值 + 地址偏移，从该地址读取一个值作为实际存储地址
 * 4. 将源寄存器的值存储到实际存储地址中
 */
void execute_sti(uint16_t instr){ 
    uint16_t r0 = (instr >> 9) & 0x7;
    uint16_t offset = sign_extend(instr & 0x1FF, 9);
    mem_write(mem_read(reg[R_PC] + offset), reg[r0]);
}

/*
 * STR指令执行函数
 * 
 * 该函数实现LC-3计算机中的STR（Store Register）指令功能，用于将寄存器的值存储到内存中。
 * 
 * 指令格式：
 * - 0111 SR BaseR Offset6
 * 
 * 参数:
 *   instr - 16位的STR指令编码
 * 
 * 执行过程:
 * 1. 解析指令获取源寄存器r0、基址寄存器r1和6位的偏移量
 * 2. 对偏移量进行符号扩展，将其转换为16位的地址偏移
 * 3. 计算实际存储地址：基址寄存器r1的值 + 地址偏移
 * 4. 将源寄存器的值存储到计算出的存储地址中
 */
void execute_str(uint16_t instr){ 
    uint16_t r0 = (instr >> 9) & 0x7;
    uint16_t r1 = (instr >> 6) & 0x7;
    uint16_t offset = sign_extend(instr & 0x3F, 6);
    mem_write(reg[r1] + offset, reg[r0]);
}

/*
 * BR指令执行函数
 * 
 * 该函数实现LC-3计算机中的BR（Branch）指令功能，根据条件码寄存器的值来决定是否跳转到指定地址执行程序
 * 
 * 指令格式：
 * - 0000 n z p PCOffset9
 * 
 * 参数:
 *   instr - 16位的BR指令编码
 * 
 * 执行过程:
 * 1. 解析指令获取条件标志位（n, z, p）和9位的PC偏移量
 * 2. 对PC偏移量进行符号扩展，转换为16位的地址偏移
 * 3. 检查条件标志位是否与当前条件码寄存器状态匹配
 * 4. 如果匹配，则将PC寄存器更新为当前PC值加上偏移量，实现程序跳转
 */
void execute_br(uint16_t instr){
    uint16_t flag = (instr >> 9) & 0x7;           // 提取条件标志位(n,z,p)
    uint16_t pc_offset = sign_extend(instr & 0x1FF, 9); // 符号扩展9位偏移量为16位
    if (flag & reg[R_COND]) {                     // 检查条件标志是否匹配当前条件码
        reg[R_PC] += pc_offset;                     // 更新PC值，实现跳转
    }
}

/*
 * JMP/RET指令执行函数
 * 
 * 该函数实现LC-3计算机中的JMP（Jump）和RET（Return）指令功能，
 * 用于无条件跳转到指定地址执行程序。
 * 
 * 指令格式：
 * - 1100 000 BaseR 000000
 * 
 * 参数:
 *   instr - 16位的JMP/RET指令编码
 * 
 * 执行过程:
 * 1. 解析指令获取基址寄存器编号
 * 2. 将PC寄存器的值更新为基址寄存器中的值，实现跳转
 */
void execute_jmp(uint16_t instr){ 
    uint16_t baseR = (instr >> 6) & 0x7;
    reg[R_PC] = reg[baseR];  // 将PC寄存器的值更新为基址寄存器baseR的值，实现跳转
}

/*
 * JSR/JSRR指令执行函数
 * 
 * 该函数实现LC-3计算机中的JSR（Jump to Subroutine）和JSRR（Jump to Subroutine Register）指令功能，
 * 用于实现子程序调用。JSR使用PC相对寻址，而JSRR使用寄存器间接寻址。
 * 
 * 指令格式：
 * - JSR:  0100 1 PCOffset11
 * - JSRR: 0100 0 00 BaseR 000000
 * 
 * 参数:
 *   instr - 16位的JSR/JSRR指令编码
 * 
 * 执行过程:
 * 1. 将当前PC值（即返回地址）保存到R7寄存器中
 * 2. 根据指令的第11位判断是JSR还是JSRR模式
 * 3. JSR模式：解析11位PC偏移量，进行符号扩展后与当前PC相加，得到目标地址
 * 4. JSRR模式：使用基址寄存器中的值作为目标地址
 * 5. 更新PC寄存器为计算出的目标地址，实现跳转到子程序
 */
void execute_jsr(uint16_t instr){ 
    reg[R_R7] = reg[R_PC];  // 将当前PC值保存到R7寄存器，作为子程序返回地址
    
    if ((instr >> 11) & 1) {
        // JSR格式：使用PC相对寻址
        uint16_t pc_offset = sign_extend(instr & 0x7FF, 11);  // 提取并符号扩展11位偏移量
        reg[R_PC] += pc_offset;  // 更新PC为目标地址（当前PC + 偏移量）
    } else {
        // JSRR格式：使用寄存器间接寻址
        uint16_t r1 = (instr >> 6) & 0x7;  // 提取基址寄存器编号
        reg[R_PC] = reg[r1];  // 更新PC为基址寄存器中的地址值
    }
}

/*
 * GETC陷阱例程
 */
void trap_getc()
{
    reg[R_R0] = (uint16_t)getchar();
}

/*
 * OUT陷阱例程
 */
void trap_out()
{
    putc((char)reg[R_R0], stdout);
    fflush(stdout);
}

/*
 * PUTS陷阱例程
 */
void trap_puts()
{
    uint16_t* c = memory + reg[R_R0];
    while (*c) {
        putc((char)*c, stdout);
        ++c;
    }
    fflush(stdout);
}

/*
 * IN陷阱例程
 */
void trap_in()
{
    printf("Enter a character: ");
    char c = getchar();
    reg[R_R0] = (uint16_t)c;
}

/*
 * PUTSP陷阱例程
 */
void trap_putsp()
{
    uint16_t* c = memory + reg[R_R0];
    while (*c) {
        char char1 = (*c) & 0xFF;
        putc(char1, stdout);
        char char2 = (*c) >> 8;
        if (char2) putc(char2, stdout);
        ++c;
    }
    fflush(stdout);
}

/*
 * HALT陷阱例程
 */
void trap_halt()
{
    // 不输出任何内容，只是正常退出
    // printf("HALT\n");
    // fflush(stdout);
}

/*
 * TRAP指令实现
 */
void execute_trap(uint16_t instr)
{
    uint16_t trap_vector = instr & 0xFF;
    
    switch (trap_vector) {
        case TRAP_GETC:
            trap_getc();
            break;
        case TRAP_OUT:
            trap_out();
            break;
        case TRAP_PUTS:
            trap_puts();
            break;
        case TRAP_IN:
            trap_in();
            break;
        case TRAP_PUTSP:
            trap_putsp();
            break;
        case TRAP_HALT:
            trap_halt();
            break;
        default:
            printf("Unknown trap vector: 0x%02x\n", trap_vector);
            exit(1);
    }
}

/**
 * 执行指令
 */
int run_vm(){
    int running = 1;
    while (running) { 
        uint16_t instr = mem_read(reg[R_PC]++);//取指
        uint16_t op = instr >> 12; //解码
        //执行
        switch (op) {
            case OP_BR:
                execute_br(instr);
                break;
            case OP_ADD:
                execute_add(instr);
                break;
            case OP_LD:
                execute_ld(instr);
                break;
            case OP_ST:
                execute_st(instr);
                break;
            case OP_JSR:
                execute_jsr(instr);
                break;
            case OP_AND:
                execute_and(instr);
                break;
            case OP_LDR:
                execute_ldr(instr);
                break;
            case OP_STR:
                execute_str(instr);
                break;
            case OP_RTI:
                printf("Aborting: RTI instruction not implemented\n");
                exit(1);
            case OP_NOT:
                execute_not(instr);
                break;
            case OP_LDI:
                execute_ldi(instr);
                break;
            case OP_STI:
                execute_sti(instr);
                break;
            case OP_JMP:
                execute_jmp(instr);
                break;
            case OP_RES:
                printf("Aborting: RES instruction not implemented\n");
                exit(1);
            case OP_LEA:
                execute_lea(instr);
                break;
            case OP_TRAP:
                execute_trap(instr);
                if ((instr & 0xFF) == TRAP_HALT) {
                    running = 0;
                }
                break;
            default:
                printf("Aborting: Unknown opcode 0x%x\n", op);
                exit(1);
        }
        
    }
    return 0;
}
