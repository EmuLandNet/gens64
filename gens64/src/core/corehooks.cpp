// gens64: the hooks the CPU cores call when tracing is on (Starscream, Mem_M68k_asm.c): they pass the
// access to the tracer of the interface through core_host.h (Core_Trace_Access, Core_Trace_Exec).
// hook_address, hook_value, hook_pc (and _cd) are defined in core_state.cpp.
#include "corehooks.h"
#include "core_host.h"

#define defhook(name)\
void hook_##name##()\
{\
	hook_pc &= 0xFFFFFF;\
	Core_Trace_Access(CORE_TRACE_##name);\
}
#define defhook_cd(name)\
void hook_##name##_cd()\
{\
	hook_pc_cd &= 0xFFFFFF;\
	Core_Trace_Access(CORE_TRACE_##name##_cd);\
}
#define defhooks(size)\
	defhook(read_##size)\
	defhook(write_##size)\
	defhook_cd(read_##size)\
	defhook_cd(write_##size)

#define defvramhook(name,size)\
void hook_##name##_vram_##size##()\
{\
	Core_Trace_Access(CORE_TRACE_##name##_vram_##size);\
}

#define defvramhooks(size)\
	defvramhook(read,size)\
	defvramhook(write,size)

defhooks(byte)
defhooks(word)
defhooks(dword)

defvramhooks(byte)
defvramhooks(word)

void hook_exec()
{
	hook_pc &= 0xFFFFFF;
	Core_Trace_Exec(0);
}
void hook_exec_cd()
{
	hook_pc_cd &= 0xFFFFFF;
	Core_Trace_Exec(1);
}