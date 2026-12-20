/* winecrt0's: a Wine DLL without one of its own stays loaded */
#include <windows.h>
HRESULT WINAPI DllCanUnloadNow(void) { return S_FALSE; }
