#ifndef FONT5X7_H_
#define FONT5X7_H_

#include <stdbool.h>
#include <stdint.h>

/*
 * Returns five vertical columns for one 5x7 character.
 * The '@' character is intentionally drawn as a degree symbol.
 */
bool Font5x7_GetGlyph(char character, uint8_t columns[5]);

#endif
