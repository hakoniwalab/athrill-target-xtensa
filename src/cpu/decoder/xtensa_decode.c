#include "xtensa_decode.h"

/* The constants of the compare-with-immediate branches. */
static const sint32 branch_constants[16] = {
	-1, 1, 2, 3, 4, 5, 6, 7, 8, 10, 12, 16, 32, 64, 128, 256
};
static const sint32 unsigned_branch_constants[16] = {
	32768, 65536, 2, 3, 4, 5, 6, 7, 8, 10, 12, 16, 32, 64, 128, 256
};

static uint32 collect_bits(uint32 code, const XtensaOperandLayout *layout)
{
	uint32 value = 0U;
	uint32 i;

	for (i = 0U; i < XTENSA_SLICE_MAX; i++) {
		const XtensaBitSlice *slice = &layout->slice[i];

		if (slice->count == 0U) {
			break;
		}
		value |= ((code >> slice->from) & ((1U << slice->count) - 1U)) << slice->to;
	}
	return value;
}

static sint32 sign_extend(uint32 value, uint32 width)
{
	uint32 sign = 1U << (width - 1U);

	return (sint32)((value ^ sign) - sign);
}

static sint32 operand_value(uint32 code, uint32 pc, const XtensaOperandLayout *layout)
{
	uint32 bits = collect_bits(code, layout);
	uint32 width = layout->width;

	switch (layout->kind) {
	case XTENSA_OPERAND_MR23:
		return (sint32)(bits + 2U);
	case XTENSA_OPERAND_IMM8:
	case XTENSA_OPERAND_IMM8_SH8:
	case XTENSA_OPERAND_IMM12M:
	case XTENSA_OPERAND_IMM8N_7:
		return sign_extend(bits, width);
	case XTENSA_OPERAND_IMM1_16:
		return (sint32)(bits + 1U);
	case XTENSA_OPERAND_SHIMM1_31:
		return 32 - (sint32)bits;
	case XTENSA_OPERAND_IMM1N_15:
		return (bits == 0U) ? -1 : (sint32)bits;
	case XTENSA_OPERAND_IMM32N_95:
		return (bits >= 96U) ? (sint32)bits - 128 : (sint32)bits;
	case XTENSA_OPERAND_IMM64N_4N:
		return (sint32)bits - 64;
	case XTENSA_OPERAND_IMM7_22:
		return (sint32)(bits + 7U);
	case XTENSA_OPERAND_B4CONST:
		return branch_constants[bits];
	case XTENSA_OPERAND_B4CONSTU:
		return unsigned_branch_constants[bits];
	case XTENSA_OPERAND_OFFSET8M16:
	case XTENSA_OPERAND_OFFSET_128_2:
		return (sint32)(bits * 2U);
	case XTENSA_OPERAND_OFFSET8M32:
	case XTENSA_OPERAND_OFFSET4M32:
		return (sint32)(bits * 4U);
	case XTENSA_OPERAND_OFFSET_256_4:
		return sign_extend(bits, width) * 4;
	case XTENSA_OPERAND_OFFSET_256_8:
		return sign_extend(bits, width) * 8;
	case XTENSA_OPERAND_OFFSET_16_16:
	case XTENSA_OPERAND_OFFSET_64_16:
	case XTENSA_OPERAND_OFFSET_256_16:
		return sign_extend(bits, width) * 16;
	case XTENSA_OPERAND_BRTARGET:
		/* The 16-bit branches only go forward. */
		if (width == 6U) {
			return (sint32)(pc + 4U + bits);
		}
		return (sint32)(pc + 4U + (uint32)sign_extend(bits, width));
	case XTENSA_OPERAND_LTARGET:
		return (sint32)(pc + 4U + bits);
	case XTENSA_OPERAND_JUMPTARGET:
		return (sint32)(pc + 4U + (uint32)sign_extend(bits, width));
	case XTENSA_OPERAND_PCREL32CALL:
		return (sint32)((pc & ~3U) + 4U + ((uint32)sign_extend(bits, width) << 2));
	case XTENSA_OPERAND_L32RTARGET:
		/* Always backward: the upper bits of the offset are ones. */
		return (sint32)(((pc + 3U) & ~3U) + ((0xffff0000U | bits) << 2));
	default:
		/* Registers and numbers without a sign. */
		return (sint32)bits;
	}
}

static uint32 candidate_key(uint32 code)
{
	uint32 op0 = code & 15U;

	if (op0 >= 8U && op0 < 14U) {
		return op0 | (code & 0xf0U) | ((code >> 4) & 0xf00U);
	}
	return op0 | ((code >> 12) & 0xff0U);
}

std_bool xtensa_decode(uint32 code, uint32 pc, XtensaInstruction *instruction)
{
	const uint16 *candidate = &xtensa_candidates[xtensa_candidate_start[candidate_key(code)]];
	uint32 i;

	for (; *candidate != XTENSA_CANDIDATE_END; candidate++) {
		const XtensaInstructionInfo *info = &xtensa_instructions[*candidate];

		if ((code & info->mask) != info->match) {
			continue;
		}
		instruction->id = *candidate;
		instruction->length = info->length;
		instruction->operand_count = info->operand_count;
		for (i = 0U; i < info->operand_count; i++) {
			instruction->operand[i] = operand_value(code, pc,
				&xtensa_operand_layouts[info->first_operand + i]);
		}
		return TRUE;
	}
	instruction->id = XTENSA_INSTRUCTION_NUM;
	instruction->length = (uint8)xtensa_instruction_length((uint8)code);
	instruction->operand_count = 0U;
	return FALSE;
}
