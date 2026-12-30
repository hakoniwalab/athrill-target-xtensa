#ifndef ATHRILL_XTENSA_MPU_CONFIG_H
#define ATHRILL_XTENSA_MPU_CONFIG_H

#include "std_types.h"
#include "loader/elf.h"

#define MPU_CONFIG_REGION_NUM UINT_C(1)
#define MPU_ADDRESS_REGION_INX_SERIAL 0U
#ifndef EM_XTENSA
#define EM_XTENSA 94
#endif
#define ELF_MACHINE_TYPE EM_XTENSA

#endif
