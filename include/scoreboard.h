#ifndef SCOREBOARD_H
#define SCOREBOARD_H

/* 声明由汇编文件 scoreboard.S 实现并导出的函数 */
extern void update_scoreboard(int score, int level);
extern void show_scoreboard(void);

/* 声明在汇编段定义的全局排行榜数据，以便 C 语言可以进行一些可能需要的读取 */
extern int top_scores[3];
extern int top_levels[3];

/* 汇编中需要回调的外部 C 函数声明 */
extern void LCD_Clear(unsigned short Color);
extern void LCD_ShowString(unsigned short x, unsigned short y, const unsigned char *p, unsigned short color);
extern int is_sw1_pressed(void);
extern void delay_1ms(unsigned int count);

#endif /* SCOREBOARD_H */