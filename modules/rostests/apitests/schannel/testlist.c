#define STANDALONE
#include <apitest.h>

extern void func_InitSecurityInterface(void);

const struct test winetest_testlist[] =
{
    { "InitSecurityInterface", func_InitSecurityInterface },
    { 0, 0 }
};
