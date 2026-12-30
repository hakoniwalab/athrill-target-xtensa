/*
 * Prints what the decoder makes of instructions, for test/compare_objdump.py.
 * Input: lines of "address code" in hexadecimal, the code as the number whose
 * low byte is the first byte. Output: "name operand,operand,...", registers
 * with the letter of their file, addresses as @hexadecimal, all other values
 * in decimal.
 */
#include <stdio.h>

#include "xtensa_decode.h"

static const char *register_file(uint32 kind)
{
	switch (kind) {
	case XTENSA_OPERAND_AR: return "a";
	case XTENSA_OPERAND_FPR: return "f";
	case XTENSA_OPERAND_BR: return "b";
	case XTENSA_OPERAND_QR: return "q";
	case XTENSA_OPERAND_MR:
	case XTENSA_OPERAND_MR01:
	case XTENSA_OPERAND_MR23: return "m";
	case XTENSA_OPERAND_SR: return "sr";
	case XTENSA_OPERAND_UR: return "ur";
	default: return "";
	}
}

static std_bool is_address(uint32 kind)
{
	return kind == XTENSA_OPERAND_BRTARGET || kind == XTENSA_OPERAND_LTARGET ||
		kind == XTENSA_OPERAND_JUMPTARGET || kind == XTENSA_OPERAND_PCREL32CALL ||
		kind == XTENSA_OPERAND_L32RTARGET;
}

int main(void)
{
	unsigned int address;
	unsigned int code;

	while (scanf("%x %x", &address, &code) == 2) {
		XtensaInstruction instruction;
		const XtensaInstructionInfo *info;
		uint32 i;

		if (!xtensa_decode(code, address, &instruction)) {
			printf("?%u\n", (unsigned int)instruction.length);
			continue;
		}
		info = &xtensa_instructions[instruction.id];
		printf("%s", info->name);
		for (i = 0U; i < instruction.operand_count; i++) {
			uint32 kind = xtensa_operand_layouts[info->first_operand + i].kind;

			printf("%c", (i == 0U) ? ' ' : ',');
			if (is_address(kind)) {
				printf("@%x", (unsigned int)instruction.operand[i]);
			} else {
				printf("%s%d", register_file(kind), (int)instruction.operand[i]);
			}
		}
		printf("\n");
	}
	return 0;
}
