/**
 * ui.h
 *
 * 界面框架：页面表 + 事件分发。
 *
 * 事件来源（都归一成这一个枚举）：
 *   按键 SW1/SW2
 *   MPU6050 左右摇（PREV / NEXT）
 *   MPU6050 后仰（CONFIRM）
 *
 * 加一个新页面只需要在 ui.c 的 s_pages[] 里加一行，其它地方不用改。
 */

#ifndef UI_H_
#define UI_H_

#include <stdbool.h>
#include <stdint.h>

typedef enum
{
    UI_EVENT_NONE = 0,
    UI_EVENT_LEFT,      /* 左 / 上一个 */
    UI_EVENT_RIGHT,     /* 右 / 下一个 */
    UI_EVENT_UP,        /* 上 */
    UI_EVENT_DOWN,      /* 下 */
    UI_EVENT_CONFIRM,   /* 确认（主界面：进入应用） */
    UI_EVENT_BACK       /* 返回（扣屏：退出二级界面） */
} UiEvent;

/* 兼容旧名字 */
#define UI_EVENT_PREV   UI_EVENT_LEFT
#define UI_EVENT_NEXT   UI_EVENT_RIGHT

void Ui_Init(uint32_t systemClockHz);

/** 分发一个事件（切页、调亮度等）。 */
void Ui_Dispatch(UiEvent event);

/** 周期调用（建议每 5-20 ms 一次），内部只重画变化的部分。 */
void Ui_Update(void);

/** 当前页序号，从 0 开始。 */
uint8_t Ui_PageIndex(void);

/** 是否处于"已进入某个应用"的状态（false 表示在主界面列表里）。 */
bool Ui_IsInApp(void);

/*==============================================================================
 * 应用内部的多视图（子页）
 *
 * 一个应用如果有多屏内容，只需要在 enter 里注册一个 UiViewGroup，
 * 框架就会自动处理"左右倾斜翻视图、翻到头交给外层翻页"，
 * 并统一走淡入淡出转场。应用自己不用再写任何倾斜判断。
 *============================================================================*/
typedef struct
{
    uint8_t count;                  /* 视图数量，1 表示只有一屏 */
    void (*draw)(uint8_t index);    /* 画第 index 个视图 */
} UiViewGroup;

/** 注册当前应用的视图组（由页面的 enter 调用），视图序号会自动归零。 */
void Ui_SetViewGroup(const UiViewGroup *group);

/** 当前视图序号。 */
uint8_t Ui_ViewIndex(void);

/** 设置当前视图序号（页面自己翻页时用，会做范围检查）。 */
void Ui_SetViewIndex(uint8_t index);

/** 带转场地重画当前视图。 */
void Ui_RedrawView(void);

/** 回到首页（时钟），带转场。 */
void Ui_ShowHome(void);

#endif /* UI_H_ */
