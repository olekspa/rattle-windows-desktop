// All shell enumeration runs in the catalog worker's apartment. Only the
// strings and source kind cross over to Rattle. No PIDLs or COM objects do.
#define COBJMACROS
#include "desktop.h"
#include <propkey.h>

static BOOL package_name(const WCHAR *id, WCHAR *family, UINT32 cap) {
    WCHAR relative[APPLICATION_USER_MODEL_ID_MAX_LENGTH+1];
    UINT32 n = COUNT(relative);
    return id && wcschr(id,L'!') && wcslen(id) <= APPLICATION_USER_MODEL_ID_MAX_LENGTH &&
        ParseApplicationUserModelId(id,&cap,family,&n,relative) == ERROR_SUCCESS;
}
static BOOL package_id(IShellItem *item, WCHAR *id, size_t cap) {
    static const PROPERTYKEY key = INIT_PKEY_AppUserModel_ID;
    IShellItem2 *props = NULL;
    PWSTR raw = NULL;
    WCHAR family[PACKAGE_FAMILY_NAME_MAX_LENGTH+1];
    if (SUCCEEDED(IShellItem_QueryInterface(item,&IID_IShellItem2,(void **)&props))) {
        IShellItem2_GetString(props,&key,&raw);
        IShellItem2_Release(props);
    }
    if (!raw) IShellItem_GetDisplayName(item,SIGDN_PARENTRELATIVEPARSING,&raw);
    BOOL valid = package_name(raw,family,COUNT(family)) && SUCCEEDED(StringCchCopyW(id,cap,raw));
    CoTaskMemFree(raw);
    return valid;
}

// A shared label or even a custom AppUserModelID on a normal link is not
// sufficient. Require an actual AppsFolder child PIDL and no argument string.
// Never ask the shell to resolve, relink or execute a shortcut during scanning.
static void link_alias(Item *row, PCIDLIST_ABSOLUTE root) {
    IShellLinkW *link = NULL;
    IPersistFile *file = NULL;
    PIDLIST_ABSOLUTE target = NULL;
    IShellItem *item = NULL;
    WCHAR args[8] = {0};
    if (FAILED(CoCreateInstance(&CLSID_ShellLink,NULL,CLSCTX_INPROC_SERVER,
                                &IID_IShellLinkW,(void **)&link))) return;
    if (SUCCEEDED(IShellLinkW_QueryInterface(link,&IID_IPersistFile,(void **)&file)) &&
        SUCCEEDED(IPersistFile_Load(file,row->path,STGM_READ)) &&
        SUCCEEDED(IShellLinkW_GetIDList(link,&target)) && target && ILIsParent(root,target,TRUE) &&
        IShellLinkW_GetArguments(link,args,COUNT(args))==S_OK && !*args &&
        SUCCEEDED(SHCreateItemFromIDList(target,&IID_IShellItem,(void **)&item))) {
        package_id(item,row->app_id,COUNT(row->app_id));
    }
    if (item) IShellItem_Release(item);
    CoTaskMemFree(target);
    if (file) IPersistFile_Release(file);
    IShellLinkW_Release(link);
}

void scan_packages(Catalog *c, LONG *stopping) {
    IShellItem *folder = NULL;
    IEnumShellItems *items = NULL;
    PIDLIST_ABSOLUTE root = NULL;
    UINT shortcuts = c->count;
    if (FAILED(SHGetKnownFolderItem(&FOLDERID_AppsFolder,KF_FLAG_DEFAULT,NULL,&IID_IShellItem,(void **)&folder)) ||
        FAILED(IShellItem_BindToHandler(folder,NULL,&BHID_EnumItems,&IID_IEnumShellItems,(void **)&items))) {
        c->partial = TRUE;
        goto done;
    }
    for (UINT i=0; !InterlockedCompareExchange(stopping,0,0); ++i) {
        if (i >= 16384 || c->count >= LIMIT) { c->partial=TRUE; break; }
        IShellItem *entry = NULL;
        ULONG fetched = 0;
        HRESULT hr = IEnumShellItems_Next(items,1,&entry,&fetched);
        if (hr != S_OK || !entry || !fetched) {
            if (hr != S_FALSE) c->partial=TRUE;
            if (entry) IShellItem_Release(entry);
            break;
        }
        WCHAR id[APPLICATION_USER_MODEL_ID_MAX_LENGTH+1], family[PACKAGE_FAMILY_NAME_MAX_LENGTH+1];
        PWSTR name = NULL;
        if (package_id(entry,id,COUNT(id)) && package_name(id,family,COUNT(family)) &&
            SUCCEEDED(IShellItem_GetDisplayName(entry,SIGDN_NORMALDISPLAY,&name)) && name && *name) {
            Item *row = append_item(c);
            if (row) {
                row->packaged = TRUE;
                StringCchCopyW(row->app_id,COUNT(row->app_id),id);
                StringCchCopyW(row->name,TITLE,name);
                WCHAR *publisher = wcsrchr(family,L'_');
                if (publisher) *publisher=0;
                StringCchPrintfW(row->detail,COUNT(row->detail),L"Packaged  ·  %s",family);
            }
        }
        CoTaskMemFree(name);
        IShellItem_Release(entry);
    }
    if (c->count > shortcuts && SUCCEEDED(SHGetKnownFolderIDList(&FOLDERID_AppsFolder,0,NULL,&root))) {
        for (UINT i=0; i<shortcuts && !InterlockedCompareExchange(stopping,0,0); ++i) {
            link_alias(&c->items[i],root);
        }
    }
done:
    CoTaskMemFree(root);
    if (items) IEnumShellItems_Release(items);
    if (folder) IShellItem_Release(folder);
}

BOOL activate_package(const WCHAR *id) {
    WCHAR family[PACKAGE_FAMILY_NAME_MAX_LENGTH+1];
    if (!package_name(id,family,COUNT(family))) return FALSE;
    IApplicationActivationManager *manager = NULL;
    if (FAILED(CoCreateInstance(&CLSID_ApplicationActivationManager,NULL,CLSCTX_LOCAL_SERVER,
                                &IID_IApplicationActivationManager,(void **)&manager))) return FALSE;
    DWORD process_id = 0;
    HRESULT hr = IApplicationActivationManager_ActivateApplication(manager,id,NULL,AO_NOERRORUI,&process_id);
    IApplicationActivationManager_Release(manager);
    return SUCCEEDED(hr);
}
