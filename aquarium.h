/**
 * aquarium.h
 *
 * 赛博鱼缸（最小版）：3 条字符鱼巡游 + 气泡 + 倾斜影响游向。
 *
 * 和 S3 那套的区别：没有 LVGL 画布（SRAM 放不下），背景是 4bpp 点阵存 Flash，
 * 每帧逐行"背景展开 + 精灵叠加"，一行一行推给屏。
 */

#ifndef AQUARIUM_H_
#define AQUARIUM_H_

#include <stdbool.h>

#include "ui.h"

void Aq_Enter(void);
void Aq_Update(void);
bool Aq_OnEvent(UiEvent event);

#endif /* AQUARIUM_H_ */
