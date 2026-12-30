// Compare package IDs in memory only. Two links in the caller's fresh fixture
// directory intentionally point to the same application with different options.
#define COBJMACROS
#include "../src/desktop.h"
#include <stdio.h>
#include <io.h>
#include <fcntl.h>

Item *append_item(Catalog *c) {
    if (c->count>=c->capacity) return NULL;
    return &c->items[c->count++];
}
static BOOL link_to(PCIDLIST_ABSOLUTE target, const WCHAR *file, const WCHAR *args) {
    IShellLinkW *link=NULL;
    IPersistFile *persist=NULL;
    BOOL made=FALSE;
    if (SUCCEEDED(CoCreateInstance(&CLSID_ShellLink,NULL,CLSCTX_INPROC_SERVER,&IID_IShellLinkW,(void **)&link))) {
        if (SUCCEEDED(IShellLinkW_SetIDList(link,target)) &&
            SUCCEEDED(IShellLinkW_SetArguments(link,args)) &&
            SUCCEEDED(IShellLinkW_QueryInterface(link,&IID_IPersistFile,(void **)&persist))) {
            made=SUCCEEDED(IPersistFile_Save(persist,file,TRUE));
            IPersistFile_Release(persist);
        }
        IShellLinkW_Release(link);
    }
    return made;
}

int wmain(void) {
    if (FAILED(CoInitializeEx(NULL,COINIT_APARTMENTTHREADED))) return 2;
    // Check the activation interface without starting a user's application.
    IApplicationActivationManager *manager=NULL;
    if (FAILED(CoCreateInstance(&CLSID_ApplicationActivationManager,NULL,CLSCTX_LOCAL_SERVER,
                                &IID_IApplicationActivationManager,(void **)&manager))) return 13;
    IApplicationActivationManager_Release(manager);
    Catalog c={calloc(LIMIT,sizeof(Item)),0,LIMIT,FALSE};
    LONG stop=0;
    if (!c.items) return 3;
    scan_packages(&c,&stop);
    if (c.partial || !c.count) return 4;
    for (UINT i=0;i<c.count;++i) {
        const WCHAR *id=c.items[i].app_id;
        if (!*id || !c.items[i].packaged || !*c.items[i].name) return 5;
        // No output of raw identifiers. Match the externally supplied UTF-16 set.
        if (wcslen(id)>APPLICATION_USER_MODEL_ID_MAX_LENGTH) return 6;
    }
    if (_setmode(_fileno(stdin),_O_BINARY)==-1) return 7;
    UINT matched=0,total=0;
    WCHAR id[APPLICATION_USER_MODEL_ID_MAX_LENGTH+1];
    UINT n=0;
    WCHAR ch;
    while (fread(&ch,sizeof(ch),1,stdin)==1) {
        if (ch) {
            if (n>=COUNT(id)-1) return 8;
            id[n++]=ch;
        } else {
            id[n]=0;
            ++total;
            for (UINT i=0;i<c.count;++i) {
                if (!wcscmp(id,c.items[i].app_id)) { ++matched; break; }
            }
            n=0;
        }
    }
    if (n || total!=matched || c.count!=total) return 9;
    WCHAR parsing[256];
    StringCchCopyW(id,COUNT(id),c.items[0].app_id);
    StringCchPrintfW(parsing,COUNT(parsing),L"shell:AppsFolder\\%s",id);
    PIDLIST_ABSOLUTE target=NULL;
    if (FAILED(SHParseDisplayName(parsing,NULL,&target,0,NULL))) return 10;
    ZeroMemory(c.items,LIMIT*sizeof(Item));
    c.count=2;
    for (UINT i=0;i<2;++i) {
        if (!_wfullpath(c.items[i].path,i ? L"custom.lnk" : L"plain.lnk",MAX_PATH) ||
            GetFileAttributesW(c.items[i].path)!=INVALID_FILE_ATTRIBUTES ||
            !link_to(target,c.items[i].path,i ? L"--custom-profile" : L"")) return 11;
    }
    CoTaskMemFree(target);
    scan_packages(&c,&stop);
    if (wcscmp(c.items[0].app_id,id) || c.items[1].app_id[0]) return 12;
    printf("{\"matched_ids\":%u,\"unique_reference\":%u,\"alias_joined\":true,\"arguments_preserved\":true,\"activation_interface\":true}\n",matched,total);
    free(c.items);
    CoUninitialize();
    return 0;
}
