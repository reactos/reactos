#include <apitest.h>
#include <commdlg.h>
#include <string.h>

static void test_getfiletitle_streams(void)
{
    static const struct
    {
        const WCHAR *path;
        const WCHAR *title;
    } cases[] =
    {
        {L"C:\\probe\\readme.txt:ADS:$DATA", L"readme.txt:ADS:$DATA"},
        {L"C:\\probe\\readme.txt:ADS", L"readme.txt:ADS"},
        {L"readme.txt:ADS", L"readme.txt:ADS"},
        {L"1:ADS", L"1:ADS"},
        {L"1:ADS:$DATA", L"1:ADS:$DATA"},
        {L"C:\\probe\\readme.txt::$DATA", L"readme.txt::$DATA"},
        {L"C:\\probe\\readme.txt", L"readme.txt"},
    };
    WCHAR title[MAX_PATH];
    char title_a[MAX_PATH];
    unsigned int i;
    short ret;
    WORD required;

    for (i = 0; i < ARRAY_SIZE(cases); ++i)
    {
        required = lstrlenW(cases[i].title) + 1;
        ret = GetFileTitleW(cases[i].path, title, required - 1);
        ok(ret == required, "Case %u returned %d, expected %u\n", i, ret, required);

        title[0] = 0;
        ret = GetFileTitleW(cases[i].path, title, required);
        ok(!ret, "Case %u returned %d\n", i, ret);
        ok(!lstrcmpW(title, cases[i].title), "Case %u returned title %s, expected %s\n",
           i, wine_dbgstr_w(title), wine_dbgstr_w(cases[i].title));
    }

    title_a[0] = 0;
    ret = GetFileTitleA("C:\\probe\\readme.txt:ADS:$DATA", title_a, ARRAY_SIZE(title_a));
    ok(!ret, "GetFileTitleA returned %d\n", ret);
    ok(!strcmp(title_a, "readme.txt:ADS:$DATA"), "GetFileTitleA returned title %s\n", title_a);
}

START_TEST(GetFileTitle)
{
    test_getfiletitle_streams();
}
