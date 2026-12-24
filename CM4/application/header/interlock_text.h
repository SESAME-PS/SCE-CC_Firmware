/*
 * interlock_text.h
 *
 * The interlocks and the warnings as text, with the name of each active bit
 * (spec interlock_print). The USB info page and the command STATE:GENERAL:S
 * use the same function, so both show the same text.
 */

#ifndef INTERLOCK_TEXT_H_
#define INTERLOCK_TEXT_H_

#include <stddef.h>

/* Write the text into out (at most max characters with the end character; a
 * text that is too long is cut). It shows INTERLOCKS, the first and the second
 * interlock with their UTC times, the interlocks that INTERLOCKS_MASK disables,
 * and WARNINGS. It only reads: only the operator Reset clears a bit. The text
 * with all bits set has about 900 characters. Returns the number of characters
 * in out. */
size_t interlock_text_write(char *out, size_t max);

#endif /* INTERLOCK_TEXT_H_ */
