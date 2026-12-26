#define _CRTIMP
#include <precomp.h>
#include "math/libm.h"

/*********************************************************************
 *              _wcstof_l  (MSVCR120.@)
 */
float CDECL _wcstof_l( const wchar_t *str, wchar_t **end, _locale_t locale )
{
    double ret = _wcstod_l(str, end, locale);
    if (ret && isfinite(ret)) {
        float f = ret;
        if (!f || !isfinite(f))
            *_errno() = ERANGE;
    }
    return ret;
}

/*********************************************************************
 *              wcstof  (MSVCR120.@)
 */
float CDECL wcstof( const wchar_t *str, wchar_t **end )
{
    return _wcstof_l(str, end, NULL);
}

#ifdef _WIN64
void* __imp_wcstof = wcstof;
#else
void* _imp__wcstof = wcstof;
#endif
