#include "desktop.h"

// The Rattle directory worker owns its handles, OVERLAPPED and storage.
// Keep these thin so the caller can immediately inspect GetLastError().
API BOOL desk_ReadDirectoryChangesW(HANDLE dir, void *buf, DWORD len, BOOL subtree,
    DWORD filter, DWORD *written, OVERLAPPED *op, LPOVERLAPPED_COMPLETION_ROUTINE completion) {
    return ReadDirectoryChangesW(dir, buf, len, subtree, filter, written, op, completion);
}
API HANDLE desk_CreateEventW(SECURITY_ATTRIBUTES *security, BOOL manual, BOOL initial, LPCWSTR name) {
    return CreateEventW(security, manual, initial, name);
}
API BOOL desk_GetOverlappedResult(HANDLE file, OVERLAPPED *op, DWORD *transferred, BOOL wait) {
    return GetOverlappedResult(file, op, transferred, wait);
}
API BOOL desk_CancelIoEx(HANDLE file, OVERLAPPED *op) {
    return CancelIoEx(file, op);
}
API HANDLE desk_FindFirstFileW(LPCWSTR name, WIN32_FIND_DATAW *data) {
    return FindFirstFileW(name, data);
}
API BOOL desk_FindClose(HANDLE search) {
    return FindClose(search);
}
