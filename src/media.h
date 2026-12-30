#pragma once
#define MEDIA_READY (WM_APP+19)
typedef struct {
    unsigned width,height,source_width,source_height,pages;
    const unsigned char *pixels;
    HICON icon;
    WCHAR text[1100];
} Media;
#ifdef __cplusplus
extern "C" {
#endif
// All calls here are on the UI thread. Results are borrowed for one paint.
const Media *media_get(HWND owner,const WCHAR *path,UINT64 size,UINT64 stamp,unsigned priority,COLORREF background);
void media_reset(BOOL clear);
void media_receive(void);
void media_stop(void);
#ifdef __cplusplus
}
#endif
