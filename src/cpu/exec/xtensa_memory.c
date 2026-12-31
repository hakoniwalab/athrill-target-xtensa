/*
 * Loads and stores, and the instructions with their decode cache.
 */
#include "xtensa_exec.h"
#include "esp32s3_bluetooth.h"
#ifdef ATHRILL_ENABLE_JIT
#include "xtensa_jit.h"
#endif
#include "bus.h"
#include "cpu.h"
#include "cpuemu_ops.h"
#include "mpu_ops.h"
#include <stdlib.h>
#include <string.h>

Std_ReturnType xtensa_fault(TargetCoreType *core, const char *reason, uint32 address)
{
	core->fault = reason;
	core->fault_address = address;
	return STD_E_SEGV;
}

/* Below this address the chip has nothing: a pointer that is NULL, or not much more */
#define LOWEST_ADDRESS 0x3c000000U

/*
 * Nothing is at the address. An exception where the chip has nothing either;
 * elsewhere the simulator may miss a device, and has to say so.
 */
static Std_ReturnType no_memory(TargetCoreType *core, uint32 cause, const char *reason, uint32 address)
{
	if (address < LOWEST_ADDRESS) {
		return xtensa_address_exception(core, cause, address);
	}
	return xtensa_fault(core, reason, address);
}

/* What is not memory changes in the order of the clocks. */
static std_bool in_order(void)
{
	return cpuemu_get_clock() <= virtual_cpu.target_state.device.order_limit;
}

/* The host's memory at the address; NULL when it is none for all of the size */
static uint8 *host_memory(TargetCoreType *core, uint32 address, uint32 size, std_bool write)
{
	XtensaMemoryWindow *window = &core->memory_window;
	uint32 offset = address - window->start;

	if (!window->valid || (offset >= window->size)) {
		window->valid = mpu_get_memory_window(core->core_id, address, &window->start, &window->size,
			&window->data, &window->writable) == STD_E_OK;
		if (!window->valid) {
			return NULL;
		}
		offset = address - window->start;
	}
	if ((size > (window->size - offset)) || (write && !window->writable)) {
		return NULL;
	}
	return &window->data[offset];
}

Std_ReturnType xtensa_load(TargetCoreType *core, uint32 address, uint32 size, uint32 *value)
{
	const uint8 *memory = host_memory(core, address, size, FALSE);
	Std_ReturnType err;
	uint16 half = 0U;
	uint8 byte = 0U;

	*value = 0U;
	if (memory != NULL) {
		memcpy(value, memory, size);
#ifdef ATHRILL_ENABLE_JIT
		xtensa_jit_fill(core, address, FALSE);
#endif
		return STD_E_OK;
	}
	if (!in_order()) {
		return XTENSA_E_ORDER;
	}
#ifdef ATHRILL_ENABLE_POLL_FAST_FORWARD
	virtual_cpu.target_state.device.live_read = TRUE;
#endif
	if (size == 4U) {
		err = bus_get_data32(core->core_id, address, value);
	}
	else if (size == 2U) {
		err = bus_get_data16(core->core_id, address, &half);
		*value = half;
	}
	else {
		err = bus_get_data8(core->core_id, address, &byte);
		*value = byte;
	}
	if (err != STD_E_OK) {
		return no_memory(core, XTENSA_CAUSE_LOAD_PROHIBITED, "load from an address without memory or device", address);
	}
	return STD_E_OK;
}

Std_ReturnType xtensa_store(TargetCoreType *core, uint32 address, uint32 size, uint32 value)
{
	uint8 *memory = host_memory(core, address, size, TRUE);
	Std_ReturnType err;

	if (memory != NULL) {
		memcpy(memory, &value, size);
#ifdef ATHRILL_ENABLE_JIT
		xtensa_jit_written(&virtual_cpu.target_state.device, memory, size);
		xtensa_jit_fill(core, address, TRUE);
#endif
		return STD_E_OK;
	}
	if (!in_order()) {
		return XTENSA_E_ORDER;
	}
	if (size == 4U) {
		err = bus_put_data32(core->core_id, address, value);
	}
	else if (size == 2U) {
		err = bus_put_data16(core->core_id, address, (uint16)value);
	}
	else {
		err = bus_put_data8(core->core_id, address, (uint8)value);
	}
	if (err != STD_E_OK) {
		return no_memory(core, XTENSA_CAUSE_STORE_PROHIBITED, "store to an address without memory or device", address);
	}
#ifdef ATHRILL_ENABLE_JIT
	if (virtual_cpu.target_state.device.jit != NULL
		&& mpu_get_host_memory(core->core_id, address, size, TRUE, &memory) == STD_E_OK) {
		xtensa_jit_written(&virtual_cpu.target_state.device, memory, size);
	}
#endif
	return STD_E_OK;
}

static void free_page(XtensaDecodePage *page)
{
	if (page != NULL) {
		free(page->instructions);
		free(page);
	}
}

void xtensa_forget_code(TargetCoreType *core)
{
	uint32 i;

	core->code_page = NULL;
	for (i = 0U; i < XTENSA_DECODE_DIRECTORY_SIZE; i++) {
		free_page(core->decode_pages[i]);
		core->decode_pages[i] = NULL;
	}
}

/* NULL: the page is not wholly in memory. */
static XtensaDecodePage *find_page(TargetCoreType *core, uint32 address)
{
	XtensaDecodePage **place = &core->decode_pages[(address / XTENSA_PAGE_SIZE) % XTENSA_DECODE_DIRECTORY_SIZE];
	XtensaDecodePage *page = *place;
	uint8 *code;

	if ((page != NULL) && (page->address == address)) {
		return page;
	}
	if (mpu_get_host_memory(core->core_id, address, XTENSA_PAGE_SIZE, FALSE, &code) != STD_E_OK) {
		return NULL;
	}
	free_page(page);
	page = calloc(1U, sizeof(*page));
	if (page != NULL) {
		page->address = address;
		page->code = code;
	}
	*place = page;
	return page;
}

/* A call writes the return address into the window of the called function. */
static uint32 window_steps(const XtensaInstruction *instruction)
{
	const XtensaOperandLayout *layout = &xtensa_operand_layouts[xtensa_instructions[instruction->id].first_operand];
	uint32 steps = 0U;
	uint32 i;

	switch (instruction->id) {
	case XTENSA_ENTRY:
		return 0U;	/* checks by itself */
	case XTENSA_CALL4:
	case XTENSA_CALLX4:
		steps = 1U;
		break;
	case XTENSA_CALL8:
	case XTENSA_CALLX8:
		steps = 2U;
		break;
	case XTENSA_CALL12:
	case XTENSA_CALLX12:
		steps = 3U;
		break;
	default:
		break;
	}
	for (i = 0U; i < instruction->operand_count; i++) {
		uint32 step = (uint32)instruction->operand[i] / XTENSA_WINDOW_UNIT;

		if ((layout[i].kind == XTENSA_OPERAND_AR) && (step > steps)) {
			steps = step;
		}
	}
	return steps;
}

/* The call has already set PS.CALLINC. The ROM starts with its own ENTRY. */
static void redirect(const XtensaBluetooth *bluetooth, TargetCoreType *core, XtensaDecodedInstruction *entry)
{
	XtensaInstruction *instruction = &entry->instruction;
	uint32 i;

	for (i = 0U; i < bluetooth->count; i++) {
		const BluetoothEntry *target = &bluetooth->entries[i];
		uint8 *memory;

		if (target->pc != core->reg.pc) {
			continue;
		}
		entry->checked = target->size;
		if (target->size == 0U) {
			if (instruction->id != XTENSA_ENTRY || instruction->operand[0] != 1) {
				return;
			}
		}
		else if (mpu_get_host_memory(core->core_id, target->pc, target->size, FALSE, &memory) != STD_E_OK
			|| memcmp(memory, target->bytes, target->size) != 0) {
			return;
		}
		instruction->id = XTENSA_J;
		instruction->operand_count = 1U;
		instruction->operand[0] = (sint32)target->address;
		return;
	}
}

static Std_ReturnType decode(TargetCoreType *core, uint32 code, XtensaDecodedInstruction *entry)
{
	const XtensaBluetooth *bluetooth = virtual_cpu.target_state.device.bluetooth;

	entry->mask = 0xffffffffU >> (32U - (8U * xtensa_instruction_length((uint8)code)));
	entry->code = code & entry->mask;
	if (!xtensa_decode(entry->code, core->reg.pc, &entry->instruction)) {
		entry->instruction.id = XTENSA_ILL;	/* no instruction of this processor */
		entry->instruction.length = xtensa_instruction_length((uint8)code);
		entry->instruction.operand_count = 0U;
	}
	entry->checked = 0U;
	if (bluetooth != NULL) {
		redirect(bluetooth, core, entry);
	}
	entry->execute = xtensa_executors[entry->instruction.id];
	entry->window_steps = window_steps(&entry->instruction);
	return STD_E_OK;
}

/* At the end of a page, or where the memory map has no whole page */
static Std_ReturnType fetch_bytes(TargetCoreType *core, XtensaDecodedInstruction *entry)
{
	uint32 pc = core->reg.pc;
	uint32 length = 1U;
	uint32 code = 0U;
	uint32 i;

	for (i = 0U; i < length; i++) {
		uint8 *byte;

		if (mpu_get_host_memory(core->core_id, pc + i, 1U, FALSE, &byte) != STD_E_OK) {
			return no_memory(core, XTENSA_CAUSE_FETCH_PROHIBITED, "code outside the memory", pc + i);
		}
		code |= (uint32)*byte << (8U * i);
		length = xtensa_instruction_length((uint8)code);
	}
	return decode(core, code, entry);
}

/* A new place in the page; NULL: the host has no memory */
static XtensaDecodedInstruction *add_instruction(XtensaDecodePage *page, uint32 offset)
{
	if (page->count == page->capacity) {
		uint32 capacity = (page->capacity == 0U) ? 64U : (page->capacity * 2U);
		XtensaDecodedInstruction *instructions = realloc(page->instructions, capacity * sizeof(*instructions));

		if (instructions == NULL) {
			return NULL;
		}
		page->instructions = instructions;
		page->capacity = capacity;
	}
	page->count++;
	page->place[offset] = (uint16)page->count;
	return &page->instructions[page->count - 1U];
}

Std_ReturnType xtensa_fetch(TargetCoreType *core, XtensaDecodedInstruction *single,
	const XtensaDecodedInstruction **instruction)
{
	uint32 offset = core->reg.pc & XTENSA_PAGE_MASK;
	uint32 address = core->reg.pc - offset;
	XtensaDecodePage *page = core->code_page;
	XtensaDecodedInstruction *entry = NULL;
	Std_ReturnType err;
	uint32 code;

	if ((page == NULL) || (page->address != address)) {
		page = find_page(core, address);
		core->code_page = page;
	}
	*instruction = single;
	if ((page == NULL) || (offset > (XTENSA_PAGE_SIZE - 4U))) {
		return fetch_bytes(core, single);
	}
	memcpy(&code, &page->code[offset], sizeof(code));
	if (page->place[offset] != 0U) {
		entry = &page->instructions[page->place[offset] - 1U];
		if ((code & entry->mask) == entry->code) {
			*instruction = entry;
			return STD_E_OK;
		}
	}
	err = decode(core, code, single);
	/* The instruction alone cannot tell whether the rest of the function
	 * has changed, e.g. when another page of flash takes its place. */
	if (err != STD_E_OK || single->checked > single->instruction.length) {
		return err;
	}
	if (entry == NULL) {
		entry = add_instruction(page, offset);
	}
	if (entry != NULL) {
		*entry = *single;
	}
	return STD_E_OK;
}
