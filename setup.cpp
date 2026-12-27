#define WIN32_LEAN_AND_MEAN
#define UNICODE
#define _UNICODE
#define NOMINMAX
#include <windows.h>
#include <shlobj.h>
#include <compressapi.h>
#include <bcrypt.h>
#include <cstdio>
#include <string>
#include <vector>
#include <algorithm>
#include "payload.h"
#pragma comment(lib,"cabinet.lib")
#pragma comment(lib,"bcrypt.lib")
#pragma comment(lib,"shell32.lib")
#pragma comment(lib,"user32.lib")
using std::wstring;

static void require(bool ok, const wchar_t *message) {
    if (!ok) throw message;
}
struct Handle {
    HANDLE h;
    ~Handle() { if(h!=INVALID_HANDLE_VALUE) CloseHandle(h); }
};
static void read_exact(HANDLE f,void *buf,DWORD len) {
    DWORD n=0;
    require(ReadFile(f,buf,len,&n,nullptr) && n==len,L"Incomplete installer.");
}
static void verify(HANDLE file) {
    LARGE_INTEGER size{},start{};
    require(GetFileSizeEx(file,&size) && size.QuadPart>archive_size,L"Invalid size.");
    start.QuadPart=size.QuadPart-archive_size;
    require(SetFilePointerEx(file,start,nullptr,FILE_BEGIN),L"Cannot locate payload.");
    BCRYPT_ALG_HANDLE alg=nullptr;
    BCRYPT_HASH_HANDLE hash=nullptr;
    require(BCryptOpenAlgorithmProvider(&alg,BCRYPT_SHA256_ALGORITHM,nullptr,0)==0 &&
            BCryptCreateHash(alg,&hash,nullptr,0,nullptr,0,0)==0,L"Cannot initialize SHA-256.");
    std::vector<BYTE> buf(1024*1024);
    for(long long left=archive_size; left>0;) {
        DWORD n=(DWORD)std::min<long long>(buf.size(),left);
        read_exact(file,buf.data(),n);
        require(BCryptHashData(hash,buf.data(),n,0)==0,L"Cannot verify payload.");
        left-=n;
    }
    BYTE digest[32];
    require(BCryptFinishHash(hash,digest,32,0)==0 &&
            memcmp(digest,archive_digest,32)==0,L"Payload verification failed.");
    BCryptDestroyHash(hash);
    BCryptCloseAlgorithmProvider(alg,0);
    require(SetFilePointerEx(file,start,nullptr,FILE_BEGIN),L"Cannot rewind.");
}
static wstring destination(const wchar_t *path) {
    wstring s(path);
    require(s.size()>=4 && s[1]==L':' && s[2]==L'\\' &&
            s.find(L':',2)==wstring::npos && s.find(L'/')==wstring::npos &&
            s.find(L'*')==wstring::npos && s.find(L'?')==wstring::npos &&
            s.back()!=L' ' && s.back()!=L'.' && s.back()!=L'\\',L"Use an absolute local path with a new folder name.");
    WCHAR full[32768];
    DWORD len=GetFullPathNameW(s.c_str(),32768,full,nullptr);
    require(len && len<32768 && s==full,L"Use a canonical absolute path.");
    wstring root=L"\\\\?\\"+s;
    require(GetFileAttributesW(root.c_str())==INVALID_FILE_ATTRIBUTES && GetLastError()==ERROR_FILE_NOT_FOUND,
            L"Destination already exists or its parent is unavailable. Select a new folder.");
    return root;
}
static void install(HANDLE file,const wstring &dest) {
    BYTE nonce[12];
    require(BCryptGenRandom(nullptr,nonce,sizeof nonce,BCRYPT_USE_SYSTEM_PREFERRED_RNG)==0,L"Cannot create temporary directory.");
    wstring tmp=dest+L".staging-";
    for(auto b:nonce) {
        const wchar_t *digits=L"0123456789abcdef";
        tmp+=digits[b>>4];tmp+=digits[b&15];
    }
    require(CreateDirectoryW(tmp.c_str(),nullptr),L"Cannot create staging folder.");
    DECOMPRESSOR_HANDLE codec=nullptr;
    require(CreateDecompressor(COMPRESS_ALGORITHM_XPRESS_HUFF,nullptr,&codec),L"Windows decompression unavailable.");
    std::vector<BYTE> input(chunk_size*2),output(chunk_size);
    for(auto &entry:files) {
        wstring name=entry.path;
        for(size_t i=0;i<name.size();i++) if(name[i]==L'\\') {
            wstring dir=tmp+L"\\"+name.substr(0,i);
            require(CreateDirectoryW(dir.c_str(),nullptr)||GetLastError()==ERROR_ALREADY_EXISTS,L"Cannot create directory.");
            DWORD a=GetFileAttributesW(dir.c_str());
            require((a&FILE_ATTRIBUTE_DIRECTORY) && !(a&FILE_ATTRIBUTE_REPARSE_POINT),L"Invalid directory.");
        }
        Handle out{CreateFileW((tmp+L"\\"+name).c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr)};
        require(out.h!=INVALID_HANDLE_VALUE,L"Cannot create SDK file.");
        for(unsigned long long remaining=entry.length;remaining;) {
            DWORD packed;
            read_exact(file,&packed,sizeof packed);
            require(packed>0 && packed<=input.size(),L"Bad block size.");
            read_exact(file,input.data(),packed);
            SIZE_T count=0;
            require(Decompress(codec,input.data(),packed,output.data(),output.size(),&count) &&
                    count==std::min<unsigned long long>(remaining,chunk_size),L"Invalid block.");
            DWORD written=0;
            require(WriteFile(out.h,output.data(),(DWORD)count,&written,nullptr)&&written==count,L"Cannot write SDK file.");
            remaining-=count;
        }
    }
    CloseDecompressor(codec);
    require(MoveFileExW(tmp.c_str(),dest.c_str(),MOVEFILE_WRITE_THROUGH),L"Cannot publish SDK folder.");
}
int wmain(int argc,wchar_t **argv) {
    bool interactive=argc==1;
    try {
        WCHAR path[32768];
        DWORD len=GetModuleFileNameW(nullptr,path,32768);
        require(len && len<32768,L"Cannot locate installer.");
        Handle in{CreateFileW(path,GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_SEQUENTIAL_SCAN,nullptr)};
        require(in.h!=INVALID_HANDLE_VALUE,L"Cannot read installer.");
        verify(in.h);
        if(argc==2 && !wcscmp(argv[1],L"--verify")) { puts("Payload SHA-256 verified");return 0; }
        wstring target;
        if(interactive) {
            WCHAR local[MAX_PATH];
            require(SUCCEEDED(SHGetFolderPathW(nullptr,CSIDL_LOCAL_APPDATA,nullptr,0,local)),L"Cannot locate LocalAppData.");
            target=wstring(local)+L"\\RabbitBlood";
            if(MessageBoxW(nullptr,(L"Install RabbitBlood x64 in "+target+L"?\nNo system PATH or registry changes.").c_str(),L"RabbitBlood Setup",MB_OKCANCEL)!=IDOK) return 2;
        } else {
            require(argc==3 && !wcscmp(argv[1],L"--dir"),L"Use --verify or --dir followed by a new folder.");
            target=argv[2];
        }
        install(in.h,destination(target.c_str()));
        wstring message=L"RabbitBlood installed in "+target+L"\nOpen README.md to get started.";
        if(interactive) MessageBoxW(nullptr,message.c_str(),L"RabbitBlood Setup",MB_OK);
        else wprintf(L"%ls\n",message.c_str());
        return 0;
    } catch(const wchar_t *error) {
        if(interactive) MessageBoxW(nullptr,error,L"RabbitBlood Setup",MB_ICONERROR);
        else fwprintf(stderr,L"%ls\n",error);
        return 1;
    }
}
