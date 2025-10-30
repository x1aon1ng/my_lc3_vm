#include "vm.h"
#include <stdio.h>
#include <stdlib.h>

// 声明run_vm函数
int run_vm(void);

int main(int argc, char *argv[]){
    if(argc < 2){
        printf("ERROR: No image file given\n");
        exit(2);
    }
    
    // 初始化寄存器
    for(int i = 0; i < R_COUNT; i++){
        reg[i] = 0;
    }
    
    reg[R_COND]  = FL_ZRO;
    reg[R_PC] = PC_START;

    disable_input_buffering();
    
    for(int i = 1; i < argc; i++){
        if(read_image(argv[i]) == 0){
            printf("Failed to load image: %s\n", argv[i]);
            exit(1);
        }
    }

    int result = run_vm();
    restore_input_buffering();

    return result;
}