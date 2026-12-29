#pragma once
#include <JuceHeader.h>
#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
 #include <shellapi.h>
 #include <objbase.h>
 #include <wincrypt.h>
 #include <wintrust.h>
 #include <softpub.h>
 #include <string>
 #undef min
 #undef max
 #undef near
 #undef far
 #undef small

namespace hw::setup {
// The caller has verified the file and holds it open against replacement.
inline int launchInstaller(const juce::File& installer) {
    const std::wstring path(installer.getFullPathName().toWideCharPointer());
    const std::wstring parent(installer.getParentDirectory().getFullPathName().toWideCharPointer());
    // Preserve Internet-zone prompts even though the browser was not involved.
    const HANDLE zone=CreateFileW((path+L":Zone.Identifier").c_str(),GENERIC_WRITE,FILE_SHARE_READ,
                                  nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(zone==INVALID_HANDLE_VALUE)return 1;
    constexpr char payload[]="[ZoneTransfer]\r\nZoneId=3\r\n";
    DWORD written=0;
    const bool marked=WriteFile(zone,payload,sizeof(payload)-1,&written,nullptr) && written==sizeof(payload)-1;
    CloseHandle(zone);
    if(!marked)return 1;
    SHELLEXECUTEINFOW open{};
    open.cbSize=sizeof(open);
    open.fMask=SEE_MASK_NOASYNC;
    open.lpVerb=L"open";
    open.lpFile=path.c_str();
    open.lpDirectory=parent.c_str();
    open.nShow=SW_SHOWNORMAL;
    const auto com=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED|COINIT_DISABLE_OLE1DDE);
    const bool opened=ShellExecuteExW(&open)!=FALSE;
    if(SUCCEEDED(com))CoUninitialize();
    return opened?0:1;
}
// Called on the install worker. Only the verified vendor UI handles credentials,
// licence acceptance and elevation. Keep the file and its directory in place
// from signature verification until Windows has launched the installer.
inline int launchKilohearts(const juce::File& installer) {
    if(installer.getFileName()!="Kilohearts Installer.exe")return 3;
    const std::wstring path(installer.getFullPathName().toWideCharPointer());
    const std::wstring parent(installer.getParentDirectory().getFullPathName().toWideCharPointer());
    struct Locked {
        HANDLE h;
        ~Locked(){if(h!=INVALID_HANDLE_VALUE)CloseHandle(h);}
        bool regular()const{
            BY_HANDLE_FILE_INFORMATION info{};
            return h!=INVALID_HANDLE_VALUE && GetFileInformationByHandle(h,&info)
                && !(info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT);
        }
    };
    Locked directory{CreateFileW(parent.c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE,
                                 nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr)};
    if(!directory.regular())return 1;
    Locked exe{CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,
                           FILE_FLAG_OPEN_REPARSE_POINT,nullptr)};
    if(!exe.regular())return 1;

    // Use the signer from this successful WinVerifyTrust invocation, never a
    // certificate from an unrelated signature or a timestamp countersignature.
    WINTRUST_FILE_INFO file{};
    file.cbStruct=sizeof(file);
    file.pcwszFilePath=path.c_str();
    file.hFile=exe.h;
    WINTRUST_DATA trust{};
    trust.cbStruct=sizeof(trust);
    trust.dwUIChoice=WTD_UI_NONE;
    trust.fdwRevocationChecks=WTD_REVOKE_WHOLECHAIN;
    trust.dwUnionChoice=WTD_CHOICE_FILE;
    trust.pFile=&file;
    trust.dwStateAction=WTD_STATEACTION_VERIFY;
    trust.dwProvFlags=WTD_REVOCATION_CHECK_CHAIN_EXCLUDE_ROOT|WTD_DISABLE_MD2_MD4|WTD_MOTW;
    GUID action=WINTRUST_ACTION_GENERIC_VERIFY_V2;
    bool verified=false;
    if(WinVerifyTrust(nullptr,&action,&trust)==ERROR_SUCCESS && trust.hWVTStateData){
        auto* data=WTHelperProvDataFromStateData(trust.hWVTStateData);
        auto* signer=data?WTHelperGetProvSignerFromChain(data,0,FALSE,0):nullptr;
        auto* leaf=signer?WTHelperGetProvCertFromChain(signer,0):nullptr;
        if(leaf && leaf->pCert){
            char commonName[]=szOID_COMMON_NAME;
            wchar_t publisher[128]{};
            constexpr wchar_t expected[]=L"Kilohearts AB";
            const auto n=CertGetNameStringW(leaf->pCert,CERT_NAME_ATTR_TYPE,0,commonName,publisher,128);
            verified=n==sizeof(expected)/sizeof(wchar_t) && _wcsicmp(publisher,expected)==0;
        }
    }
    trust.dwStateAction=WTD_STATEACTION_CLOSE;
    WinVerifyTrust(nullptr,&action,&trust);
    if(!verified)return 3;

    return launchInstaller(installer);
}
}
#endif
