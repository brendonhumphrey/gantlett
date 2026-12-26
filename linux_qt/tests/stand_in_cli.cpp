// tst_ui's stand-in for claude.exe on Windows, where a script can't be one: it leaves a file
// named "ran" beside itself and fails, so no test reaches the person's real CLI.
#include <windows.h>

#include <string>

int main()
{
    std::wstring path(32768, L'\0');
    path.resize(GetModuleFileNameW(nullptr, path.data(), DWORD(path.size())));
    path.replace(path.find_last_of(L'\\') + 1, std::wstring::npos, L"ran");
    const HANDLE ran = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (ran != INVALID_HANDLE_VALUE)
        CloseHandle(ran);
    return 1;
}
