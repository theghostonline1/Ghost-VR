/* winedmo.dll as one PE module: the only part of Wine's ntuser.h its unixlib.h names */
#pragma once
#include <windef.h>
struct dispatch_callback_params { UINT64 callback; };
