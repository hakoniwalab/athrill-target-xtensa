#ifndef XTENSA_DECODE_H
#define XTENSA_DECODE_H

#include "xtensa_instructions.h"

typedef struct {
	uint16 id;	/* XtensaInstructionId */
	uint8 length;	/* bytes */
	uint8 operand_count;
	/*
	 * In the order of the assembler. A register file: the number of the
	 * register. Anything else: the value itself; a branch, a call, a loop
	 * and L32R have the address they mean.
	 */
	sint32 operand[XTENSA_OPERAND_MAX];
} XtensaInstruction;

/* The length in bytes follows from the first byte. */
static inline uint32 xtensa_instruction_length(uint8 first)
{
	uint32 op0 = first & 15U;

	if (op0 < 8U) {
		return 3U;
	}
	return (op0 < 14U) ? 2U : 4U;
}

/*
 * The instruction at pc. code has its bytes from the low bits on; bits past
 * the length are ignored. FALSE: no instruction of this processor. The length
 * is set in both cases.
 */
std_bool xtensa_decode(uint32 code, uint32 pc, XtensaInstruction *instruction);

#endif
