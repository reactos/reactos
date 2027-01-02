
#include "precomp.h"

SECURITY_STATUS WINAPI schan_CompleteAuthToken(PCtxtHandle phContext,
 PSecBufferDesc pToken)
{
    return SEC_E_UNSUPPORTED_FUNCTION;
}

SECURITY_STATUS WINAPI schan_ImpersonateSecurityContext(PCtxtHandle phContext)
{
    return SEC_E_UNSUPPORTED_FUNCTION;
}
