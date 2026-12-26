/* Standalone Musashi v3.4 configuration for Zero Point (MC68000 @ 16 MHz) on Nintendo 3DS */
#ifndef M68KCONF__HEADER
#define M68KCONF__HEADER

#include <stdint.h>

#ifndef INLINE
#define INLINE static inline
#endif

#define OPT_OFF             0
#define OPT_ON              1
#define OPT_SPECIFY_HANDLER 2

#define M68K_COMPILE_FOR_MAME      OPT_OFF

#define M68K_EMULATE_010           OPT_OFF
#define M68K_EMULATE_EC020         OPT_OFF
#define M68K_EMULATE_020           OPT_OFF
#define M68K_EMULATE_040           OPT_OFF

#define M68K_SEPARATE_READS        OPT_OFF
#define M68K_SIMULATE_PD_WRITES    OPT_OFF

/* Autovector + auto-clear on interrupt acknowledge (matches MAME irq2_line_hold) */
#define M68K_EMULATE_INT_ACK       OPT_OFF
#define M68K_INT_ACK_CALLBACK(A)   your_int_ack_handler_function(A)

#define M68K_EMULATE_BKPT_ACK      OPT_OFF
#define M68K_BKPT_ACK_CALLBACK()   your_bkpt_ack_handler_function()

#define M68K_EMULATE_TRACE         OPT_OFF

#define M68K_EMULATE_RESET         OPT_OFF
#define M68K_RESET_CALLBACK()      your_reset_handler_function()

#define M68K_EMULATE_FC            OPT_OFF
#define M68K_SET_FC_CALLBACK(A)    your_set_fc_handler_function(A)

#define M68K_MONITOR_PC            OPT_OFF
#define M68K_SET_PC_CALLBACK(A)    your_pc_changed_handler_function(A)

#define M68K_INSTRUCTION_HOOK      OPT_OFF
#define M68K_INSTRUCTION_CALLBACK() your_instruction_hook_function()

#define M68K_EMULATE_PREFETCH      OPT_OFF
#define M68K_EMULATE_ADDRESS_ERROR OPT_OFF

#define M68K_LOG_ENABLE            OPT_OFF
#define M68K_LOG_1010_1111         OPT_OFF
#define M68K_LOG_FILEHANDLE        some_file_handle

#define M68K_USE_64_BIT            OPT_OFF

#endif /* M68KCONF__HEADER */
