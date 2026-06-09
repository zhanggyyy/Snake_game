.section .text
.align 2
.global update_scoreboard
.global show_scoreboard
.global top_scores
.global top_levels

# ------------------------------------------------------------------------------
# 数据段：在 .sbss 弱初始化存储区开辟持久化排行榜
# 哪怕多次开启游戏，只要不硬按 Reset 复位键，这里的值就会保持持久
# ------------------------------------------------------------------------------
.section .sbss
.align 2
top_scores:  .space 12  # 保存前三名分数 (3 * 4 字节)
top_levels:  .space 12  # 保存前三名对应的关卡代号 (3 * 4 字节，1=1-1, 2=1-2, 3=1-3)

# ------------------------------------------------------------------------------
# 只读数据段：定义静态字符串标签
# ------------------------------------------------------------------------------
.section .rodata
.align 2
str_title:    .string "=== SCOREBOARD ==="
str_rank1:    .string "1. L1-"
str_rank2:    .string "2. L1-"
str_rank3:    .string "3. L1-"
str_score:    .string " Score: "
str_footer:   .string "Press SW1 to Exit"

.section .text
.align 2

# ==============================================================================
# 汇编函数 1: void update_scoreboard(int score, int level)
# 输入: a0 = 这一局的分数, a1 = 这一局的关卡 (1-3)
# 职责: 纯 RISC-V 汇编实现多级排序插入算法，不使用任何外部 C 语言处理
# ==============================================================================
update_scoreboard:
    mv t0, a0           # t0 = 待存入的新分数
    mv t1, a1           # t1 = 待存入的新关卡难度

    la t2, top_scores
    la t3, top_levels

    # --- 比较第一名 (Slot 0) ---
    lw s0, 0(t2)        # s0 = S0
    lw s1, 0(t3)        # s1 = L0

    bgt t0, s0, .insert_at_0   # 分数更高，直接插入第1名
    bne t0, s0, .compare_with_1 # 分数较低，去和第2名对比
    bgt t1, s1, .insert_at_0   # 分数相同，若关卡更难，则替换之（次排序条件准则）

.compare_with_1:
    # --- 比较第二名 (Slot 1) ---
    lw s2, 4(t2)        # s2 = S1
    lw s3, 4(t3)        # s3 = L1

    bgt t0, s2, .insert_at_1
    bne t0, s2, .compare_with_2
    bgt t1, s3, .insert_at_1

.compare_with_2:
    # --- 比较第三名 (Slot 2) ---
    lw s4, 8(t2)        # s4 = S2
    lw s5, 8(t3)        # s5 = L2

    bgt t0, s4, .insert_at_2
    bne t0, s4, .exit_update
    bgt t1, s5, .insert_at_2
    j .exit_update

.insert_at_0:
    # Slot 1 顺移至 Slot 2
    lw s2, 4(t2)
    lw s3, 4(t3)
    sw s2, 8(t2)
    sw s3, 8(t3)

    # Slot 0 顺移至 Slot 1
    sw s0, 4(t2)
    sw s1, 4(t3)

    # 存入 Slot 0
    sw t0, 0(t2)
    sw t1, 0(t3)
    j .exit_update

.insert_at_1:
    # Slot 1 顺移至 Slot 2
    sw s2, 8(t2)
    sw s3, 8(t3)

    # 存入 Slot 1
    sw t0, 4(t2)
    sw t1, 4(t3)
    j .exit_update

.insert_at_2:
    # 存入 Slot 2
    sw t0, 8(t2)
    sw t1, 8(t3)

.exit_update:
    ret


# ==============================================================================
# 内部汇编函数: void int_to_str(int val, char *buf)
# 输入: a0 = 非负整数, a1 = 字符缓冲区地址
# 职责: 纯汇编实现十进制数转换成 ASCII 字符串并实现原地翻转，规避 C 标准库 sprintf
# ==============================================================================
int_to_str:
    mv t0, a1           # t0 指向写入缓冲区的游标
    mv t1, a0           # t1 用于保存计算余数
.L_digit_loop:
    li t2, 10
    rem t3, t1, t2      # t3 = t1 % 10 (使用 M 扩展硬件除/模指令)
    div t1, t1, t2      # t1 = t1 / 10
    addi t3, t3, 48     # 将数字转换成 '0' - '9'
    sb t3, 0(t0)
    addi t0, t0, 1
    bnez t1, .L_digit_loop
    sb zero, 0(t0)      # 写入 null 终止符

    # 原地反转字符数组 [a1 ... t0-1]
    mv t1, a1           # 左指针
    addi t2, t0, -1     # 右指针
.L_reverse_loop:
    bge t1, t2, .L_reverse_done
    lb t3, 0(t1)
    lb t4, 0(t2)
    sb t4, 0(t1)
    sb t3, 0(t2)
    addi t1, t1, 1
    addi t2, t2, -1
    j .L_reverse_loop
.L_reverse_done:
    ret


# ==============================================================================
# 汇编函数 2: void show_scoreboard(void)
# 职责: 加载并渲染完整的 Top-3 高分榜界面，捕获 SW1 按键随时返回主菜单
# ==============================================================================
show_scoreboard:
    # 构造标准运行时栈帧 (16 字节对齐)
    addi sp, sp, -48
    sw ra, 44(sp)
    sw s0, 40(sp)
    sw s1, 36(sp)
    sw s2, 32(sp)
    sw s3, 28(sp)
    sw s4, 24(sp)
    sw s5, 20(sp)

    # 1. 刷全屏黑色
    li a0, 0            # BLACK = 0x0000
    call LCD_Clear

    # 2. 绘制标题栏 (x=10, y=5)
    li a0, 10
    li a1, 5
    la a2, str_title
    li a3, 0xFFFF       # WHITE
    call LCD_ShowString

    # ---------------- 渲染排行榜前三名 ----------------
    la t0, top_scores
    la t1, top_levels
    
    # --- 渲染第 1 名 ---
    lw s0, 0(t0)        # s0 = 分数 0
    lw s1, 0(t1)        # s1 = 关卡 0

    # 显示 "1. L1-"
    li a0, 10
    li a1, 25
    la a2, str_rank1
    li a3, 0xFFE0       # YELLOW
    call LCD_ShowString

    # 将关卡转换后显示
    addi t0, s1, 48     # 数字转 ASCII
    sb t0, 16(sp)       # 保存在局部栈空间 lvl_buf
    sb zero, 17(sp)
    li a0, 58
    li a1, 25
    addi a2, sp, 16
    li a3, 0xFFE0       # YELLOW
    call LCD_ShowString

    # 显示 " Score: "
    li a0, 66
    li a1, 25
    la a2, str_score
    li a3, 0xFFE0       # YELLOW
    call LCD_ShowString

    # 转换分数
    mv a0, s0
    addi a1, sp, 20     # 在 20(sp) 起留出 16 字节缓冲区
    call int_to_str

    # 显示分数
    li a0, 114
    li a1, 25
    addi a2, sp, 20
    li a3, 0xFFE0       # YELLOW
    call LCD_ShowString

    # --- 渲染第 2 名 ---
    la t0, top_scores
    la t1, top_levels
    lw s0, 4(t0)
    lw s1, 4(t1)

    li a0, 10
    li a1, 40
    la a2, str_rank2
    li a3, 0x07E0       # GREEN
    call LCD_ShowString

    addi t0, s1, 48
    sb t0, 16(sp)
    sb zero, 17(sp)
    li a0, 58
    li a1, 40
    addi a2, sp, 16
    li a3, 0x07E0       # GREEN
    call LCD_ShowString

    li a0, 66
    li a1, 40
    la a2, str_score
    li a3, 0x07E0       # GREEN
    call LCD_ShowString

    mv a0, s0
    addi a1, sp, 20
    call int_to_str

    li a0, 114
    li a1, 40
    addi a2, sp, 20
    li a3, 0x07E0       # GREEN
    call LCD_ShowString

    # --- 渲染第 3 名 ---
    la t0, top_scores
    la t1, top_levels
    lw s0, 8(t0)
    lw s1, 8(t1)

    li a0, 10
    li a1, 55
    la a2, str_rank3
    li a3, 0x07E0       # GREEN
    call LCD_ShowString

    addi t0, s1, 48
    sb t0, 16(sp)
    sb zero, 17(sp)
    li a0, 58
    li a1, 55
    addi a2, sp, 16
    li a3, 0x07E0       # GREEN
    call LCD_ShowString

    li a0, 66
    li a1, 55
    la a2, str_score
    li a3, 0x07E0       # GREEN
    call LCD_ShowString

    mv a0, s0
    addi a1, sp, 20
    call int_to_str

    li a0, 114
    li a1, 55
    addi a2, sp, 20
    li a3, 0x07E0       # GREEN
    call LCD_ShowString

    # --- 渲染底部导航提示 ---
    li a0, 20
    li a1, 70
    la a2, str_footer
    li a3, 0xF800       # RED
    call LCD_ShowString

.L_key_poll:
    # 延迟 20ms 防死循环过度空转
    li a0, 20
    call delay_1ms

    # 轮询获取 C 实现的 SW1 按键
    call is_sw1_pressed
    bnez a0, .L_exit_scoreboard
    j .L_key_poll

.L_exit_scoreboard:
    # 释放栈空间，恢复被调者保存的寄存器
    lw ra, 44(sp)
    lw s0, 40(sp)
    lw s1, 36(sp)
    lw s2, 32(sp)
    lw s3, 28(sp)
    lw s4, 24(sp)
    lw s5, 20(sp)
    addi sp, sp, 48
    ret