#include "gd32vf103.h"
#include "systick.h"
#include "lcd/lcd.h"
#include "scoreboard.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ==============================================================================
 *  宏定义与配置
 * ============================================================================== */
#define CELL_SIZE     8
#define GRID_WIDTH    20
#define GRID_HEIGHT   8   /* 游戏网格高度为 8，顶部 16 像素留给状态栏 */
#define HEADER_HEIGHT 16

/* 游戏网格元素定义 */
#define CELL_EMPTY   0
#define CELL_SNAKE   1
#define CELL_COIN    2
#define CELL_GEM     3
#define CELL_WALL    4
#define CELL_PORTAL  5
#define CELL_AI      6

/* 游戏方向 */
typedef struct {
    int x;
    int y;
} Point;

/* 蛇结构体 */
typedef struct {
    Point body[100];
    int length;
    int dir_x;
    int dir_y;
} Snake;

/* 游戏全局变量 */
static uint8_t current_grid[GRID_WIDTH][GRID_HEIGHT];
static uint8_t prev_grid[GRID_WIDTH][GRID_HEIGHT];

static Snake player;
static Snake ai_snake;
static int ai_alive = 0;

static int game_score = 0;
static int current_level = 1; /* 1=1-1, 2=1-2, 3=1-3 */
static int game_over = 0;

/* 道具属性 */
static int item_spawned = 0;
static int item_x = 0;
static int item_y = 0;
static uint8_t item_type = CELL_COIN; /* CELL_COIN or CELL_GEM */
static uint32_t item_spawn_time = 0;

/* 多金币系统（用于AI蛇死亡掉落） */
#define MAX_EXTRA_COINS 5
static Point extra_coins[MAX_EXTRA_COINS];
static int extra_coins_count = 0;

/* 传送门属性 */
static Point portal_A = {2, 3};
static Point portal_B = {17, 3};

/* 按键消抖时间记录 */
static uint32_t last_left_time = 0;
static uint32_t last_right_time = 0;
static uint32_t last_up_time = 0;
static uint32_t last_down_time = 0;
static uint32_t last_mid_time = 0;

/* ==============================================================================
 *  底层的硬件按键读取与初始化 (针对 Longan Nano 的 GPIO 引脚)
 * ============================================================================== */
void init_buttons(void)
{
    /* 开启 GPIO 端口时钟 */
    rcu_periph_clock_enable(RCU_GPIOA);
    rcu_periph_clock_enable(RCU_GPIOC);

    /* 配置摇杆按键为上拉输入模式 (Pull-Up) */
    /* 摇杆引脚：左(PA4), 下(PA5), 右(PA6), 上(PA3), 中键(PA1) */
    gpio_init(GPIOA, GPIO_MODE_IPU, GPIO_OSPEED_50MHZ, 
              GPIO_PIN_1 | GPIO_PIN_3 | GPIO_PIN_4 | GPIO_PIN_5 | GPIO_PIN_6 | GPIO_PIN_0);
    
    /* 配置板载 SW2 按键为上拉输入 (PC13) */
    gpio_init(GPIOC, GPIO_MODE_IPU, GPIO_OSPEED_50MHZ, GPIO_PIN_13);
}

int is_left_pressed(void)  { return (gpio_input_bit_get(GPIOA, GPIO_PIN_4) == RESET); }
int is_right_pressed(void) { return (gpio_input_bit_get(GPIOA, GPIO_PIN_6) == RESET); }
int is_up_pressed(void)    { return (gpio_input_bit_get(GPIOA, GPIO_PIN_3) == RESET); }
int is_down_pressed(void)  { return (gpio_input_bit_get(GPIOA, GPIO_PIN_5) == RESET); }
int is_mid_pressed(void)   { return (gpio_input_bit_get(GPIOA, GPIO_PIN_1) == RESET); }
int is_sw1_pressed(void)   { return (gpio_input_bit_get(GPIOA, GPIO_PIN_0) == RESET); }
int is_sw2_pressed(void)   { return (gpio_input_bit_get(GPIOC, GPIO_PIN_13) == RESET); }

/* ==============================================================================
 *  按键输入消抖处理 (300毫秒延迟要求)
 * ============================================================================== */
int is_left_debounced(void) {
    if (is_left_pressed()) {
        uint32_t now = get_timer_value() / (SystemCoreClock / 4000ULL);
        if (now - last_left_time > 300) { last_left_time = now; return 1; }
    }
    return 0;
}
int is_right_debounced(void) {
    if (is_right_pressed()) {
        uint32_t now = get_timer_value() / (SystemCoreClock / 4000ULL);
        if (now - last_right_time > 300) { last_right_time = now; return 1; }
    }
    return 0;
}
int is_up_debounced(void) {
    if (is_up_pressed()) {
        uint32_t now = get_timer_value() / (SystemCoreClock / 4000ULL);
        if (now - last_up_time > 300) { last_up_time = now; return 1; }
    }
    return 0;
}
int is_down_debounced(void) {
    if (is_down_pressed()) {
        uint32_t now = get_timer_value() / (SystemCoreClock / 4000ULL);
        if (now - last_down_time > 300) { last_down_time = now; return 1; }
    }
    return 0;
}
int is_mid_debounced(void) {
    if (is_mid_pressed()) {
        uint32_t now = get_timer_value() / (SystemCoreClock / 4000ULL);
        if (now - last_mid_time > 300) { last_mid_time = now; return 1; }
    }
    return 0;
}

/* ==============================================================================
 *  系统精准时间获取（单位：毫秒）
 * ============================================================================== */
uint32_t get_system_time_ms(void)
{
    return (uint32_t)(get_timer_value() / (SystemCoreClock / 4000ULL));
}

/* ==============================================================================
 *  无闪烁渲染引擎 (Flicker-Free Renderer)
 * ============================================================================== */
void render_grid(void)
{
    for (int x = 0; x < GRID_WIDTH; x++) {
        for (int y = 0; y < GRID_HEIGHT; y++) {
            /* 仅在网格状态发生改变时重绘该网格，消除画面抖动闪烁 */
            if (current_grid[x][y] != prev_grid[x][y]) {
                uint16_t color = BLACK;
                switch (current_grid[x][y]) {
                    case CELL_SNAKE:  color = GREEN;   break;
                    case CELL_COIN:   color = YELLOW;  break;
                    case CELL_GEM:    color = GBLUE;   break; /* 紫蓝色宝石 */
                    case CELL_WALL:   color = GRAY;    break;
                    case CELL_PORTAL: color = RED;     break;
                    case CELL_AI:     color = BLUE;    break;
                    default:          color = BLACK;   break;
                }
                /* 局部填充网格像素 */
                LCD_Fill(x * CELL_SIZE, HEADER_HEIGHT + y * CELL_SIZE, 
                         (x + 1) * CELL_SIZE - 1, HEADER_HEIGHT + (y + 1) * CELL_SIZE - 1, 
                         color);
                
                /* 同步上一帧状态 */
                prev_grid[x][y] = current_grid[x][y];
            }
        }
    }
}

/* ==============================================================================
 *  状态栏实时刷新渲染
 * ============================================================================== */
void draw_header(void)
{
    char buf[32];
    /* 绘制状态栏底部分割线 */
    LCD_DrawLine(0, HEADER_HEIGHT - 1, 159, HEADER_HEIGHT - 1, GRAY);
    
    /* 实时显示：关卡、当前分数、历史最高分 */
    sprintf(buf, "L:1-%d S:%02d H:%02d", current_level, game_score, top_scores[0]);
    LCD_ShowString(2, 1, (const unsigned char *)buf, WHITE);
}

/* ==============================================================================
 *  随机道具生成
 * ============================================================================== */
void spawn_item(void)
{
    int attempts = 0;
    while (attempts < 100) {
        int rx = rand() % GRID_WIDTH;
        int ry = rand() % GRID_HEIGHT;

        /* 避开非空位置 */
        if (current_grid[rx][ry] == CELL_EMPTY) {
            item_x = rx;
            item_y = ry;
            item_spawned = 1;
            item_spawn_time = get_system_time_ms();

            /* 关卡 1-2 拥有 50% 的概率产生宝石 */
            if (current_level == 2 && (rand() % 100 < 50)) {
                item_type = CELL_GEM;
                current_grid[rx][ry] = CELL_GEM;
            } else {
                item_type = CELL_COIN;
                current_grid[rx][ry] = CELL_COIN;
            }
            break;
        }
        attempts++;
    }
}

/* ==============================================================================
 *  死亡身体溶解消散动画
 * ============================================================================== */
void play_death_animation(void)
{
    /* 逐步让贪吃蛇的身体在地图上变成红色，再从尾部依次消除 */
    for (int i = 0; i < player.length; i++) {
        int px = player.body[i].x;
        int py = player.body[i].y;
        LCD_Fill(px * CELL_SIZE, HEADER_HEIGHT + py * CELL_SIZE, 
                 (px + 1) * CELL_SIZE - 1, HEADER_HEIGHT + (py + 1) * CELL_SIZE - 1, RED);
        delay_1ms(50);
    }
    delay_1ms(200);

    /* 闪烁绘制 GAME OVER 文本 */
    for (int f = 0; f < 3; f++) {
        LCD_ShowString(45, 30, (const unsigned char *)"GAME OVER", RED);
        delay_1ms(200);
        LCD_ShowString(45, 30, (const unsigned char *)"         ", BLACK);
        delay_1ms(100);
    }
    LCD_ShowString(20, 30, (const unsigned char *)"MID:Rank  SW1:Menu", WHITE);
}

/* ==============================================================================
 *  游戏启动与加载动画
 * ============================================================================== */
void play_startup_animation(void)
{
    LCD_Clear(BLACK);
    LCD_ShowString(40, 20, (const unsigned char *)"SNAKE GAME", GREEN);
    LCD_ShowString(30, 45, (const unsigned char *)"CS110 Project", WHITE);
    
    /* 贪吃蛇围绕屏幕边缘爬行特效 */
    for (int x = 0; x < 20; x++) {
        LCD_Fill(x * 8, 72, x * 8 + 6, 78, YELLOW);
        delay_1ms(20);
    }
    for (int y = 9; y >= 0; y--) {
        LCD_Fill(152, y * 8, 158, y * 8 + 6, GREEN);
        delay_1ms(20);
    }
    delay_1ms(300);
}

/* ==============================================================================
 *  主菜单界面（带高亮呼吸灯特效）
 * ============================================================================== */
int run_main_menu(void)
{
    int selected = 1;
    LCD_Clear(BLACK);

    while (1) {
        uint32_t ticks = get_system_time_ms();
        /* 选中项高亮颜色切换 (呼吸灯闪烁反馈) */
        uint16_t active_color = (ticks / 250) % 2 == 0 ? GREEN : YELLOW;

        LCD_ShowString(30, 5, (const unsigned char *)"SELECT LEVEL", WHITE);

        LCD_ShowString(20, 25, (const unsigned char *)"Level 1-1", (selected == 1) ? active_color : GRAY);
        LCD_ShowString(20, 40, (const unsigned char *)"Level 1-2", (selected == 2) ? active_color : GRAY);
        LCD_ShowString(20, 55, (const unsigned char *)"Level 1-3", (selected == 3) ? active_color : GRAY);
        
        LCD_ShowString(10, 70, (const unsigned char *)"Press Mid to Select", WHITE);

        /* 处理菜单导航 */
        if (is_down_debounced()) {
            selected++;
            if (selected > 3) selected = 1;
        }
        if (is_up_debounced()) {
            selected--;
            if (selected < 1) selected = 3;
        }

        /* 选中并进入游戏 */
        if (is_mid_debounced()) {
            /* 用当前时间做随机数种子 */
            srand(get_system_time_ms());
            return selected;
        }

        delay_1ms(20);
    }
}

/* ==============================================================================
 *  游戏关卡参数复位与初始化
 * ============================================================================== */
void init_game(void)
{
    game_score = 0;
    game_over = 0;
    item_spawned = 0;
    extra_coins_count = 0;

    memset(current_grid, CELL_EMPTY, sizeof(current_grid));
    memset(prev_grid, 0xFF, sizeof(prev_grid)); /* 确保第一帧强制重绘 */

    /* 初始化玩家蛇：初始位置为 (3, 4)，方向向右 */
    player.length = 3;
    player.body[0] = (Point){3, 4};
    player.body[1] = (Point){2, 4};
    player.body[2] = (Point){1, 4};
    player.dir_x = 1;
    player.dir_y = 0;

    /* 关卡 1-2：布置物理障碍物墙体以及传送门 */
    if (current_level == 2) {
        current_grid[4][1] = CELL_WALL;
        current_grid[4][6] = CELL_WALL;
        current_grid[15][1] = CELL_WALL;
        current_grid[15][6] = CELL_WALL;

        current_grid[portal_A.x][portal_A.y] = CELL_PORTAL;
        current_grid[portal_B.x][portal_B.y] = CELL_PORTAL;
    }

    /* 关卡 1-3：初始化机器 AI 蛇（对称坐标） */
    if (current_level == 3) {
        ai_alive = 1;
        ai_snake.length = 3;
        ai_snake.body[0] = (Point){16, 4};
        ai_snake.body[1] = (Point){17, 4};
        ai_snake.body[2] = (Point){18, 4};
        ai_snake.dir_x = -1;
        ai_snake.dir_y = 0;
    }

    /* 生成第一个道具 */
    spawn_item();

    LCD_Clear(BLACK);
    draw_header();
}

/* ==============================================================================
 *  AI 机器蛇移动与决策决策算法 (关卡 1-3)
 * ============================================================================== */
void update_ai_snake(void)
{
    if (!ai_alive) return;

    Point head = ai_snake.body[0];
    int next_dx = ai_snake.dir_x;
    int next_dy = ai_snake.dir_y;

    /* 1. 目标驱动寻路：朝最近的金币移动 (Manhattan 最优选择) */
    if (item_spawned) {
        int dx = item_x - head.x;
        int dy = item_y - head.y;

        if (abs(dx) > abs(dy)) {
            int try_dx = (dx > 0) ? 1 : -1;
            /* 保证不可以向后倒退自折断 */
            if (try_dx != -ai_snake.dir_x) {
                next_dx = try_dx; next_dy = 0;
            }
        } else {
            int try_dy = (dy > 0) ? 1 : -1;
            if (try_dy != -ai_snake.dir_y) {
                next_dy = try_dy; next_dx = 0;
            }
        }
    }

    /* 2. 障碍物碰撞检测与强制避障（边缘 1 格） */
    int check_x = head.x + next_dx;
    int check_y = head.y + next_dy;
    int blocked = 0;

    if (check_x < 0 || check_x >= GRID_WIDTH || check_y < 0 || check_y >= GRID_HEIGHT) {
        blocked = 1;
    } else if (current_grid[check_x][check_y] == CELL_WALL) {
        blocked = 1;
    }

    if (blocked) {
        /* 强制优先级避障：首要转向右侧 */
        /* 2D 旋转公式: 右转 dx' = -dy, dy' = dx */
        int rx = -ai_snake.dir_y;
        int ry = ai_snake.dir_x;

        int try_x = head.x + rx;
        int try_y = head.y + ry;

        if (try_x >= 0 && try_x < GRID_WIDTH && try_y >= 0 && try_y < GRID_HEIGHT && 
            current_grid[try_x][try_y] != CELL_WALL) {
            next_dx = rx;
            next_dy = ry;
        } else {
            /* 右侧同样受阻时，转向左侧 (dx' = dy, dy' = -dx) */
            next_dx = ai_snake.dir_y;
            next_dy = -ai_snake.dir_x;
        }
    }

    ai_snake.dir_x = next_dx;
    ai_snake.dir_y = next_dy;

    /* 计算下一帧 AI 蛇头部新位置 */
    Point new_head = {head.x + ai_snake.dir_x, head.y + ai_snake.dir_y};

    /* 边缘碰撞死锁防范 */
    if (new_head.x < 0) new_head.x = 0;
    if (new_head.x >= GRID_WIDTH) new_head.x = GRID_WIDTH - 1;
    if (new_head.y < 0) new_head.y = 0;
    if (new_head.y >= GRID_HEIGHT) new_head.y = GRID_HEIGHT - 1;

    /* 清除地图上尾部遗留 */
    Point tail = ai_snake.body[ai_snake.length - 1];
    current_grid[tail.x][tail.y] = CELL_EMPTY;

    /* 身体节数位移 */
    for (int i = ai_snake.length - 1; i > 0; i--) {
        ai_snake.body[i] = ai_snake.body[i - 1];
    }
    ai_snake.body[0] = new_head;

    /* AI 贪吃蛇拾取场上金币 */
    if (item_spawned && new_head.x == item_x && new_head.y == item_y) {
        item_spawned = 0;
        spawn_item();
    }

    /* 在当前地图网格写回 AI 标记 */
    for (int i = 0; i < ai_snake.length; i++) {
        current_grid[ai_snake.body[i].x][ai_snake.body[i].y] = CELL_AI;
    }
}

/* ==============================================================================
 *  玩家贪吃蛇的核心移动决策控制
 * ============================================================================== */
void update_player_snake(void)
{
    Point head = player.body[0];
    Point next_head = {head.x + player.dir_x, head.y + player.dir_y};

    /* 1. 关卡 1-2 双向传送门 Warp Warp */
    if (current_level == 2) {
        if (next_head.x == portal_A.x && next_head.y == portal_A.y) {
            /* 瞬移至 Portal B，并在运动方向上自动前移 1 格以避开往复陷入死锁 */
            next_head.x = portal_B.x + player.dir_x;
            next_head.y = portal_B.y + player.dir_y;
        } else if (next_head.x == portal_B.x && next_head.y == portal_B.y) {
            next_head.x = portal_A.x + player.dir_x;
            next_head.y = portal_A.y + player.dir_y;
        }
    }

    /* 2. 检查碰撞壁垒（死亡条件） */
    if (next_head.x < 0 || next_head.x >= GRID_WIDTH || next_head.y < 0 || next_head.y >= GRID_HEIGHT) {
        game_over = 1;
        return;
    }
    if (current_grid[next_head.x][next_head.y] == CELL_WALL) {
        game_over = 1;
        return;
    }

    /* 3. 检查自身身体碰撞以及敌机碰撞 */
    for (int i = 1; i < player.length; i++) {
        if (next_head.x == player.body[i].x && next_head.y == player.body[i].y) {
            game_over = 1;
            return;
        }
    }

    /* 玩家头撞上了 AI 的身体（玩家死） */
    if (ai_alive) {
        for (int i = 0; i < ai_snake.length; i++) {
            if (next_head.x == ai_snake.body[i].x && next_head.y == ai_snake.body[i].y) {
                game_over = 1;
                return;
            }
        }
    }

    /* 4. 检查是否成功拾取金币道具 */
    int ate = 0;
    if (item_spawned && next_head.x == item_x && next_head.y == item_y) {
        ate = 1;
        if (item_type == CELL_GEM) {
            game_score += 2; /* 宝石加2分 */
        } else {
            game_score += 1; /* 普通金币1分 */
        }
        item_spawned = 0;
        spawn_item();
    }

    /* 5. 拾取 AI 爆掉后遗留在地上的闪烁金币群 */
    for (int k = 0; k < extra_coins_count; k++) {
        if (next_head.x == extra_coins[k].x && next_head.y == extra_coins[k].y) {
            game_score += 1;
            player.length++; /* 长度加 1 */
            /* 移除拾取过的闪烁金币 */
            for (int j = k; j < extra_coins_count - 1; j++) {
                extra_coins[j] = extra_coins[j + 1];
            }
            extra_coins_count--;
            break;
        }
    }

    /* 6. 更新位移坐标 */
    if (!ate) {
        /* 未吃到食物：擦除尾部 */
        Point tail = player.body[player.length - 1];
        current_grid[tail.x][tail.y] = CELL_EMPTY;
        for (int i = player.length - 1; i > 0; i--) {
            player.body[i] = player.body[i - 1];
        }
    } else {
        /* 吃到食物：身体节数增加，不删尾部 */
        player.length++;
        for (int i = player.length - 1; i > 0; i--) {
            player.body[i] = player.body[i - 1];
        }
    }
    player.body[0] = next_head;

    /* 将蛇写入网格 */
    for (int i = 0; i < player.length; i++) {
        current_grid[player.body[i].x][player.body[i].y] = CELL_SNAKE;
    }
}

/* ==============================================================================
 *  AI 蛇死亡自爆掉落机制 (关卡 1-3)
 * ============================================================================== */
void check_collisions_and_drop(void)
{
    if (!ai_alive) return;

    Point ai_head = ai_snake.body[0];
    int killed = 0;

    /* AI 头部撞到玩家的蛇身 $\rightarrow$ AI 彻底爆裂 */
    for (int i = 0; i < player.length; i++) {
        if (ai_head.x == player.body[i].x && ai_head.y == player.body[i].y) {
            killed = 1;
            break;
        }
    }

    if (killed) {
        ai_alive = 0;
        /* 清空 AI 身体地图标记并生成 3 枚金币 */
        extra_coins_count = 0;
        for (int i = 0; i < ai_snake.length && extra_coins_count < MAX_EXTRA_COINS; i++) {
            Point seg = ai_snake.body[i];
            current_grid[seg.x][seg.y] = CELL_COIN;
            extra_coins[extra_coins_count++] = seg;
        }
    }
}

/* ==============================================================================
 *  关卡 1-2 及 1-3 特效逻辑更新（定时器闪烁机制）
 * ============================================================================== */
void update_environment_elements(void)
{
    uint32_t now = get_system_time_ms();

    /* 1-2：保持传送门的显示标记 */
    if (current_level == 2) {
        current_grid[portal_A.x][portal_A.y] = CELL_PORTAL;
        current_grid[portal_B.x][portal_B.y] = CELL_PORTAL;
    }

    /* 金币与宝石消失时限与闪烁预警机制 */
    if (item_spawned) {
        uint32_t elapsed = now - item_spawn_time;
        uint32_t limit = (item_type == CELL_GEM) ? 5000 : 10000; /* 宝石 5秒, 金币 10秒 */

        if (elapsed >= limit) {
            /* 彻底超时：抹除该道具，重新生成 */
            current_grid[item_x][item_y] = CELL_EMPTY;
            item_spawned = 0;
            spawn_item();
        } else if (limit - elapsed <= 2000) {
            /* 最后 2 秒高频交替闪烁，给予强烈的视觉警示 */
            if ((now / 100) % 2 == 0) {
                current_grid[item_x][item_y] = CELL_EMPTY;
            } else {
                current_grid[item_x][item_y] = item_type;
            }
        }
    }
}

/* ==============================================================================
 *  主游戏逻辑控制与按键响应
 * ============================================================================== */
void run_game_loop(void)
{
    init_game();

    while (!game_over) {
        uint32_t start_ticks = get_system_time_ms();

        /* 处理按键转向 */
        if (is_left_debounced() && player.dir_x != 1) {
            player.dir_x = -1; player.dir_y = 0;
        }
        if (is_right_debounced() && player.dir_x != -1) {
            player.dir_x = 1; player.dir_y = 0;
        }
        if (is_up_debounced() && player.dir_y != 1) {
            player.dir_x = 0; player.dir_y = -1;
        }
        if (is_down_debounced() && player.dir_y != -1) {
            player.dir_x = 0; player.dir_y = 1;
        }

        /* 强制中断退出返回主菜单 */
        if (is_sw1_pressed()) {
            return;
        }

        /* 环境渲染、移动及对抗判定 */
        update_environment_elements();
        if (current_level == 3) {
            update_ai_snake();
            check_collisions_and_drop();
        }
        update_player_snake();

        /* 绘制并输出画面 */
        render_grid();
        draw_header();

        /* 精准帧数（FPS）调节机制 */
        /* SW2 键按下触发瞬时两倍超高移动速度 */
        uint32_t target_interval = is_sw2_pressed() ? 100 : 200;
        uint32_t elapsed = get_system_time_ms() - start_ticks;
        
        if (elapsed < target_interval) {
            delay_1ms(target_interval - elapsed);
        }
    }

    /* 主循环死亡：播放溶解动画 */
    play_death_animation();

    /* 记录并启动汇编高分榜 */
    update_scoreboard(game_score, current_level);

    /* 等待用户按键选择去向：摇杆中键看排行榜，SW1直接回菜单 */
    while (1) {
        if (is_mid_debounced()) {
            show_scoreboard();
            break;
        }
        if (is_sw1_pressed()) {
            break;
        }
        delay_1ms(20);
    }
}

/* ==============================================================================
 *  系统总入口
 * ============================================================================== */
int main(void)
{
    /* 初始化硬件核心外设、时钟及 LCD 显示屏 */
    SystemInit();
    systick_config();
    Lcd_Init();
    init_buttons();

    play_startup_animation();

    while (1) {
        current_level = run_main_menu();
        run_game_loop();
    }
}