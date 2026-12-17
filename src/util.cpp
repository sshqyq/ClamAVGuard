/* util.cpp : 字符串 / 路径 / 文件 等基础工具 */
#include "app.h"
#include <stdio.h>
#include <stdlib.h>
#include <wchar.h>

/* ---------------- 编码转换 ---------------- */
std::wstring WidenA(const std::string& s)
{
    if (s.empty()) return std::wstring();
    int n = MultiByteToWideChar(CP_ACP, 0, s.c_str(), (int)s.size(), NULL, 0);
    if (n <= 0) return std::wstring();
    std::vector<wchar_t> b(n + 1);
    MultiByteToWideChar(CP_ACP, 0, s.c_str(), (int)s.size(), &b[0], n);
    b[n] = 0;
    return std::wstring(&b[0], (size_t)n);
}

std::wstring Utf8ToWide(const std::string& s)
{
    if (s.empty()) return std::wstring();
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), NULL, 0);
    if (n <= 0) return std::wstring();
    std::vector<wchar_t> b(n + 1);
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &b[0], n);
    b[n] = 0;
    return std::wstring(&b[0], (size_t)n);
}

std::string NarrowW(const std::wstring& s)
{
    if (s.empty()) return std::string();
    int n = WideCharToMultiByte(CP_ACP, 0, s.c_str(), (int)s.size(), NULL, 0, NULL, NULL);
    if (n <= 0) return std::string();
    std::vector<char> b(n + 1);
    WideCharToMultiByte(CP_ACP, 0, s.c_str(), (int)s.size(), &b[0], n, NULL, NULL);
    b[n] = 0;
    return std::string(&b[0], (size_t)n);
}

std::string WideToUtf8(const std::wstring& s)
{
    if (s.empty()) return std::string();
    int n = WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(), NULL, 0, NULL, NULL);
    if (n <= 0) return std::string();
    std::vector<char> b(n + 1);
    WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(), &b[0], n, NULL, NULL);
    b[n] = 0;
    return std::string(&b[0], (size_t)n);
}

static bool LooksUtf8(const std::string& s)
{
    size_t i = 0;
    while (i < s.size())
    {
        unsigned char c = (unsigned char)s[i];
        int need = 0;
        if (c < 0x80) { i++; continue; }
        else if ((c & 0xE0) == 0xC0) need = 1;
        else if ((c & 0xF0) == 0xE0) need = 2;
        else if ((c & 0xF8) == 0xF0) need = 3;
        else return false;
        for (int k = 1; k <= need; k++)
        {
            if (i + (size_t)k >= s.size()) return false;
            if (((unsigned char)s[i + (size_t)k] & 0xC0) != 0x80) return false;
        }
        i += (size_t)need + 1;
    }
    return true;
}

/* ClamAV 在 Windows 下输出可能是 UTF-8 也可能是本地代码页，这里做自动判断 */
std::wstring AutoWiden(const std::string& bytes)
{
    if (bytes.empty()) return std::wstring();
    if (LooksUtf8(bytes))
    {
        std::wstring w = Utf8ToWide(bytes);
        if (!w.empty()) return w;
    }
    return WidenA(bytes);
}

/* ---------------- 数值 / 时间格式化 ---------------- */
std::wstring WInt(int v)
{
    wchar_t b[32];
    b[0] = 0;
    _itow(v, b, 10);
    return std::wstring(b);
}

std::wstring WFloat(double v, int dec)
{
    char b[64];
    b[0] = 0;
    if (dec < 0) dec = 0;
    if (dec > 6) dec = 6;
    /* 8.2.0：以前 sprintf 不带长度上限。传入 NaN / 1e300 这类值时，
       "%.*f" 会展开成几百个字符，直接把 64 字节的栈缓冲写穿。
       现在先做有效性判断和有界截断，格式串再带上缓冲尺寸。 */
    if (v != v) return std::wstring(L"-");               /* NaN */
    if (v > 1e15)  v = 1e15;
    if (v < -1e15) v = -1e15;
    snprintf(b, sizeof(b), "%.*f", dec, v);
    b[sizeof(b) - 1] = 0;
    return WidenA(std::string(b));
}

std::wstring Pad2(int v)
{
    std::wstring s = WInt(v);
    if (s.size() < 2) s = std::wstring(L"0") + s;
    return s;
}

std::wstring FormatDuration(DWORD secs)
{
    return Pad2((int)(secs / 3600)) + L":" + Pad2((int)((secs / 60) % 60)) + L":" + Pad2((int)(secs % 60));
}

std::wstring HumanSize(unsigned __int64 bytes)
{
    double v = (double)bytes;
    if (bytes >= 1024ULL * 1024ULL * 1024ULL) return WFloat(v / 1073741824.0, 2) + L" GB";
    if (bytes >= 1024ULL * 1024ULL)          return WFloat(v / 1048576.0, 2) + L" MB";
    if (bytes >= 1024ULL)                    return WFloat(v / 1024.0, 1) + L" KB";
    return WInt((int)bytes) + L" B";
}

/* 1234567 -> 1,234,567 */
std::wstring FormatThousands(int v)
{
    bool neg = v < 0;
    if (neg) v = -v;
    std::wstring digits = WInt(v);
    std::wstring out;
    int cnt = 0;
    for (int i = (int)digits.size() - 1; i >= 0; i--)
    {
        out = digits[i] + out;
        if (++cnt % 3 == 0 && i > 0) out = std::wstring(L",") + out;
    }
    if (neg) out = std::wstring(L"-") + out;
    return out;
}

/* ---------------- 字符串小工具 ---------------- */
std::wstring TrimW(const std::wstring& s)
{
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == L' ' || s[a] == L'\t' || s[a] == L'\r' || s[a] == L'\n')) a++;
    while (b > a && (s[b - 1] == L' ' || s[b - 1] == L'\t' || s[b - 1] == L'\r' || s[b - 1] == L'\n')) b--;
    return s.substr(a, b - a);
}

/* 把 CRLF / LF / CR 统一成 CRLF（多行 EDIT 控件必须用 CRLF 才能正确换行） */
std::wstring NormalizeNewlinesW(const std::wstring& s)
{
    std::wstring out;
    out.reserve(s.size() + 16);
    for (size_t i = 0; i < s.size(); i++)
    {
        wchar_t ch = s[i];
        if (ch == L'\r')
        {
            out += L"\r\n";
            if (i + 1 < s.size() && s[i + 1] == L'\n') i++;
        }
        else if (ch == L'\n')
        {
            out += L"\r\n";
        }
        else out += ch;
    }
    return out;
}

bool StartsWithW(const std::wstring& s, const wchar_t* p)
{
    size_t n = wcslen(p);
    if (s.size() < n) return false;
    return s.compare(0, n, p) == 0;
}

bool EndsWithW(const std::wstring& s, const wchar_t* p)
{
    size_t n = wcslen(p);
    if (s.size() < n) return false;
    return s.compare(s.size() - n, n, p) == 0;
}

bool ContainsW(const std::wstring& s, const wchar_t* p)
{
    return s.find(p) != std::wstring::npos;
}

std::vector<std::wstring> SplitLines(const std::wstring& s)
{
    std::vector<std::wstring> out;
    std::wstring cur;
    for (size_t i = 0; i < s.size(); i++)
    {
        wchar_t c = s[i];
        if (c == L'\r') continue;
        if (c == L'\n') { out.push_back(cur); cur.clear(); }
        else cur += c;
    }
    if (!cur.empty()) out.push_back(cur);
    return out;
}

std::vector<std::wstring> SplitW(const std::wstring& s, wchar_t sep)
{
    std::vector<std::wstring> out;
    std::wstring cur;
    for (size_t i = 0; i < s.size(); i++)
    {
        if (s[i] == sep) { out.push_back(cur); cur.clear(); }
        else cur += s[i];
    }
    out.push_back(cur);
    return out;
}

/* ---------------- 路径 ---------------- */
/* 8.2.0：超长路径。
   Win32 的 ANSI/普通 API 路径上限是 260；用户的桌面被 OneDrive 重定向、
   或者隔离区/扫描目录层级很深时，绝对路径超过 260 就会直接 ERROR_PATH_NOT_FOUND，
   表现出来就是"文件明明在那儿，程序说找不到"。
   这里只在路径确实很长时才加 \\?\ 前缀（短路径保持不变，避免影响相对路径拼接）。 */
std::wstring LongPathW(const std::wstring& p)
{
    if (p.size() < 240) return p;
    if (p.size() >= 4 && p[0] == L'\\' && p[1] == L'\\' && p[2] == L'?' && p[3] == L'\\')
        return p;                                        /* 已经是长路径写法 */
    if (p.size() >= 2 && p[0] == L'\\' && p[1] == L'\\')
        return std::wstring(L"\\\\?\\UNC\\") + p.substr(2);   /* UNC：\\server\share → \\?\UNC\server\share */
    if (p.size() >= 2 && p[1] == L':')
        return std::wstring(L"\\\\?\\") + p;              /* 盘符绝对路径 */
    return p;                                             /* 相对路径不处理 */
}

bool FileExistsW(const std::wstring& p)
{
    if (p.empty()) return false;
    DWORD a = GetFileAttributesW(LongPathW(p).c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

bool DirExistsW(const std::wstring& p)
{
    if (p.empty()) return false;
    DWORD a = GetFileAttributesW(LongPathW(p).c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

bool EnsureDirW(const std::wstring& p)
{
    if (p.empty()) return false;
    if (DirExistsW(p)) return true;
    std::wstring parent = DirNameOf(p);
    if (!parent.empty() && parent != p) EnsureDirW(parent);
    if (CreateDirectoryW(p.c_str(), NULL)) return true;
    return GetLastError() == ERROR_ALREADY_EXISTS;
}

std::wstring JoinPath(const std::wstring& a, const std::wstring& b)
{
    if (a.empty()) return b;
    if (b.empty()) return a;
    std::wstring r = a;
    if (r[r.size() - 1] != L'\\' && r[r.size() - 1] != L'/') r += L"\\";
    if (b[0] == L'\\' || b[0] == L'/') r += b.substr(1);
    else r += b;
    return r;
}

std::wstring FileNameOf(const std::wstring& p)
{
    size_t k = p.find_last_of(L"\\/:");
    if (k == std::wstring::npos) return p;
    return p.substr(k + 1);
}

std::wstring DirNameOf(const std::wstring& p)
{
    size_t k = p.find_last_of(L"\\/");
    if (k == std::wstring::npos) return std::wstring();
    if (k == 2 && p.size() > 2 && p[1] == L':') return p.substr(0, 3);
    if (k == 0) return p.substr(0, 1);
    return p.substr(0, k);
}

std::wstring ExtOf(const std::wstring& p)
{
    std::wstring f = FileNameOf(p);
    size_t k = f.find_last_of(L'.');
    if (k == std::wstring::npos) return std::wstring();
    std::wstring e = f.substr(k + 1);
    for (size_t i = 0; i < e.size(); i++)
        if (e[i] >= L'A' && e[i] <= L'Z') e[i] = (wchar_t)(e[i] - L'A' + L'a');
    return e;
}

/* ---------------- 文件读写 ---------------- */
std::string ReadFileBytes(const std::wstring& p)
{
    std::string out;
    HANDLE h = CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return out;
    DWORD hi = 0;
    DWORD lo = GetFileSize(h, &hi);
    if (lo != INVALID_FILE_SIZE && lo > 0 && lo < 64 * 1024 * 1024)
    {
        out.resize(lo);
        DWORD got = 0;
        if (!ReadFile(h, &out[0], lo, &got, NULL)) out.clear();
        else out.resize(got);
    }
    CloseHandle(h);
    return out;
}

bool WriteFileBytes(const std::wstring& p, const std::string& data)
{
    EnsureDirW(DirNameOf(p));
    HANDLE h = CreateFileW(p.c_str(), GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD wrote = 0;
    bool ok = true;
    if (!data.empty())
        ok = (WriteFile(h, data.data(), (DWORD)data.size(), &wrote, NULL) != 0);
    CloseHandle(h);
    return ok;
}

/* 7.6.7：原子写 —— 先写同目录 .tmp，再 MoveFileEx 替换。
   直接 CREATE_ALWAYS 覆盖时，一旦断电/被强杀，文件就是半截：
   隔离区索引变空、排除清单被截断，比"没写成"更糟。 */
bool WriteFileBytesAtomic(const std::wstring& p, const std::string& data)
{
    EnsureDirW(DirNameOf(p));
    std::wstring tmp = p + L".tmp";
    if (!WriteFileBytes(tmp, data))
    {
        DeleteFileW(tmp.c_str());
        return WriteFileBytes(p, data);          /* 临时文件都写不了：退回直写 */
    }
    if (MoveFileExW(tmp.c_str(), p.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        return true;
    DeleteFileW(tmp.c_str());
    return WriteFileBytes(p, data);              /* 替换被占用：直写兜底 */
}

bool WriteTextFileAtomicW(const std::wstring& p, const std::wstring& text)
{
    std::string data;
    data += (char)0xEF; data += (char)0xBB; data += (char)0xBF;
    data += WideToUtf8(text);
    return WriteFileBytesAtomic(p, data);
}

std::wstring ReadTextFileW(const std::wstring& p)
{
    std::string raw = ReadFileBytes(p);
    if (raw.empty()) return std::wstring();
    if (raw.size() >= 2 && (unsigned char)raw[0] == 0xFF && (unsigned char)raw[1] == 0xFE)
        return std::wstring((const wchar_t*)(raw.data() + 2), (raw.size() - 2) / 2);
    if (raw.size() >= 3 && (unsigned char)raw[0] == 0xEF && (unsigned char)raw[1] == 0xBB && (unsigned char)raw[2] == 0xBF)
        return Utf8ToWide(raw.substr(3));
    return AutoWiden(raw);
}

bool WriteTextFileW(const std::wstring& p, const std::wstring& text)
{
    std::string data;
    data += (char)0xEF; data += (char)0xBB; data += (char)0xBF;
    data += WideToUtf8(text);
    return WriteFileBytes(p, data);
}

bool AppendTextFileW(const std::wstring& p, const std::wstring& text)
{
    EnsureDirW(DirNameOf(p));
    bool needBom = !FileExistsW(p);
    std::string data;
    if (needBom) { data += (char)0xEF; data += (char)0xBB; data += (char)0xBF; }
    data += WideToUtf8(text);
    HANDLE h = CreateFileW(p.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, NULL,
                           OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD wrote = 0;
    BOOL ok = WriteFile(h, data.data(), (DWORD)data.size(), &wrote, NULL);
    CloseHandle(h);
    return ok != 0;
}

bool FileSizeW(const std::wstring& p, unsigned __int64* out)
{
    if (!out) return false;
    WIN32_FILE_ATTRIBUTE_DATA fad;
    if (!GetFileAttributesExW(LongPathW(p).c_str(), GetFileExInfoStandard, &fad)) return false;
    *out = ((unsigned __int64)fad.nFileSizeHigh << 32) | fad.nFileSizeLow;
    return true;
}

/* ---------------- 时间 ---------------- */
std::wstring FormatFileTimeW(const FILETIME& ft)
{
    FILETIME local;
    FileTimeToLocalFileTime(&ft, &local);
    SYSTEMTIME st;
    if (!FileTimeToSystemTime(&local, &st)) return std::wstring();
    char b[80];
    b[0] = 0;
    snprintf(b, sizeof(b), "%04d-%02d-%02d %02d:%02d", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute);
    b[sizeof(b) - 1] = 0;
    return WidenA(std::string(b));
}

std::wstring NowString(const wchar_t* fmt)
{
    SYSTEMTIME st;
    GetLocalTime(&st);
    std::wstring f = fmt ? fmt : L"";
    std::wstring out;
    for (size_t i = 0; i < f.size(); i++)
    {
        if (f[i] == L'%' && i + 1 < f.size())
        {
            wchar_t c = f[i + 1];
            i++;
            if (c == L'Y') out += WInt(st.wYear);
            else if (c == L'm') out += Pad2(st.wMonth);
            else if (c == L'd') out += Pad2(st.wDay);
            else if (c == L'H') out += Pad2(st.wHour);
            else if (c == L'M') out += Pad2(st.wMinute);
            else if (c == L'S') out += Pad2(st.wSecond);
            else out += c;
        }
        else out += f[i];
    }
    return out;
}

std::wstring StampString()
{
    return NowString(L"%Y%m%d-%H%M%S");
}

std::wstring GetEnvW(const wchar_t* name)
{
    wchar_t buf[1024];
    DWORD n = GetEnvironmentVariableW(name, buf, 1023);
    if (n == 0 || n >= 1023) return std::wstring();
    buf[n] = 0;
    return std::wstring(buf);
}

std::wstring QuoteArgW(const std::wstring& s)
{
    if (!s.empty() && s.find_first_of(L" \t") == std::wstring::npos) return s;
    std::wstring r;
    r += L'"';
    size_t i = 0;
    while (i < s.size())
    {
        size_t bs = 0;
        while (i < s.size() && s[i] == L'\\') { bs++; i++; }
        if (i == s.size())
        {
            for (size_t k = 0; k < bs * 2; k++) r += L'\\';
            break;
        }
        else if (s[i] == L'"')
        {
            for (size_t k = 0; k < bs * 2 + 1; k++) r += L'\\';
            r += L'"';
        }
        else
        {
            for (size_t k = 0; k < bs; k++) r += L'\\';
            r += s[i];
        }
        i++;
    }
    r += L'"';
    return r;
}

std::wstring GetAppDataDir()
{
    wchar_t path[MAX_PATH];
    path[0] = 0;
    if (SHGetFolderPathW(NULL, CSIDL_APPDATA, NULL, 0, path) != S_OK || path[0] == 0)
    {
        std::wstring up = GetEnvW(L"APPDATA");
        if (up.empty()) up = GetEnvW(L"USERPROFILE");
        return JoinPath(up, L"ClamAVGuard");
    }
    return JoinPath(std::wstring(path), L"ClamAVGuard");
}

std::wstring GetModuleDir()
{
    wchar_t buf[MAX_PATH * 2];
    DWORD n = GetModuleFileNameW(NULL, buf, MAX_PATH * 2 - 1);
    if (n == 0) return std::wstring();
    buf[n] = 0;
    return DirNameOf(std::wstring(buf));
}

/* 程序数据根目录：优先 exe 同级目录（绿色便携），该目录不可写时退回 %APPDATA%\ClamAVGuard */
std::wstring AppRootDir()
{
    std::wstring exeDir = GetModuleDir();
    if (!exeDir.empty())
    {
        /* 用 config 子目录做可写性探测，顺便把目录建出来 */
        if (EnsureDirW(JoinPath(exeDir, L"config"))) return exeDir;
    }
    return GetAppDataDir();
}

std::vector<std::wstring> FixedDrives()
{
    std::vector<std::wstring> out;
    DWORD mask = GetLogicalDrives();
    for (int i = 0; i < 26; i++)
    {
        if (mask & (1u << i))
        {
            wchar_t root[4];
            root[0] = (wchar_t)(L'A' + i);
            root[1] = L':';
            root[2] = L'\\';
            root[3] = 0;
            if (GetDriveTypeW(root) == DRIVE_FIXED) out.push_back(std::wstring(root));
        }
    }
    return out;
}

/* ==================================================================
   威胁名称的中文化：ClamAV 的签名名是英文标识符，无法逐条翻译，
   这里按签名前缀把"类型/危害"讲清楚，具体家族名保留原文
   ================================================================== */
static bool HasWord(const std::wstring& s, const wchar_t* w)
{
    return s.find(w) != std::wstring::npos;
}

/* 返回"类型名 + 说明"，例如 "病毒（感染型，会改写程序并把自身复制到其它可执行文件）" */
std::wstring ThreatKindCn(const std::wstring& sig)
{
    std::wstring s = sig;
    for (size_t i = 0; i < s.size(); i++)
        if (s[i] >= L'A' && s[i] <= L'Z') s[i] = (wchar_t)(s[i] - L'A' + L'a');

    const bool en = (g_lang == LANG_EN);
    if (HasWord(s, L"eicar"))                 return en ? L"Test file (EICAR standard sample, not a real virus)" : L"测试文件（EICAR 标准测试样本，不是真病毒）";
    if (HasWord(s, L"ransom"))                return en ? L"Ransomware (encrypts or locks your files)" : L"勒索软件（加密或锁定你的文件索要赎金）";
    if (HasWord(s, L"miner"))                 return en ? L"Coin miner (uses GPU/CPU in the background)" : L"挖矿程序（偷偷占用显卡/CPU 资源）";
    if (HasWord(s, L"keylog"))                return en ? L"Keylogger (records keystrokes to steal passwords)" : L"键盘记录器（记录你的输入以窃取账号口令）";
    if (HasWord(s, L"rootkit"))               return en ? L"Kernel-level backdoor (hidden, very hard to remove)" : L"内核级后门（隐藏自身，极难清除）";
    if (HasWord(s, L"backdoor"))              return en ? L"Backdoor (lets an attacker control this PC)" : L"后门程序（让攻击者远程控制这台电脑）";
    if (HasWord(s, L"worm"))                  return en ? L"Worm (spreads itself through shares or exploits)" : L"蠕虫（通过漏洞或共享目录自行传播）";
    if (HasWord(s, L"trojan"))                return en ? L"Trojan (pretends to be a normal program)" : L"木马（伪装成正常程序，执行恶意操作）";
    if (HasWord(s, L"virus"))                 return en ? L"Virus (infects and copies itself into other files)" : L"病毒（感染型，会改写程序并把自身复制到其它可执行文件）";
    if (HasWord(s, L"adware"))                return en ? L"Adware (pushes ads, hijacks the home page)" : L"广告软件（强推广告、篡改主页）";
    if (HasWord(s, L"spyware") || HasWord(s, L"spy")) return en ? L"Spyware (collects and sends local data)" : L"间谍软件（收集并回传本机信息）";
    if (HasWord(s, L"phish"))                 return en ? L"Phishing (fake pages that steal credentials)" : L"钓鱼程序（伪造页面骗取账号密码）";
    if (HasWord(s, L"exploit"))               return en ? L"Exploit (runs code through a software flaw)" : L"漏洞利用（借软件漏洞执行恶意代码）";
    if (HasWord(s, L"downloader") || HasWord(s, L"dropper")) return en ? L"Downloader / dropper" : L"下载器/释放器（负责把其它恶意程序拉进来）";
    if (HasWord(s, L"pua") || HasWord(s, L"pup") || HasWord(s, L"unwanted"))
                                              return en ? L"Potentially unwanted program (bundled installers, pop-ups)" : L"潜在不受欢迎程序（可能捆绑安装、弹窗推广）";
    if (HasWord(s, L"heur"))                  return en ? L"Heuristic detection (suspicious behavior, may be a false positive)" : L"启发式检出（行为特征可疑，可能是误报）";
    if (HasWord(s, L"doc.") || HasWord(s, L"ooxml"))   return en ? L"Document macro malware" : L"文档宏病毒（打开 Office 文档时触发）";
    if (HasWord(s, L"html") || HasWord(s, L"js."))     return en ? L"Web page / script malware" : L"网页/脚本恶意代码";
    if (HasWord(s, L"unix.") || HasWord(s, L"linux"))  return en ? L"Linux malware" : L"Linux 平台恶意程序";
    if (HasWord(s, L"osx.") || HasWord(s, L"mac"))     return en ? L"macOS malware" : L"macOS 平台恶意程序";
    return en ? L"Suspicious file (matched a ClamAV signature)" : L"可疑文件（按 ClamAV 病毒特征库命中）";
}

/* 从签名名里取家族名： Win.Virus.Expiro-10015928-0 -> Expiro */
std::wstring ThreatFamily(const std::wstring& sig)
{
    std::wstring s = sig;
    size_t dash = s.rfind(L'-');
    if (dash != std::wstring::npos && dash > 0) s = s.substr(0, dash);
    size_t dot = s.rfind(L'.');
    if (dot != std::wstring::npos && dot + 1 < s.size()) s = s.substr(dot + 1);
    return s;
}

/* ==================================================================
   把病毒库时间统一成中文格式：2026年12月10日 14:26:00
   支持 "Thu Dec 10 14:26:00 2026"、"2026-12-10 14:26"、"2026-12-10" 等
   ================================================================== */
std::wstring DateCn(const std::wstring& s)
{
    std::wstring in = TrimW(s);
    if (in.empty() || in == L"-") return in;
    if (in.find(L'年') != std::wstring::npos) return in;

    std::vector<std::wstring> tok;
    std::wstring cur;
    for (size_t i = 0; i < in.size(); i++)
    {
        if (in[i] == L' ' || in[i] == L'\t')
        {
            if (!cur.empty()) { tok.push_back(cur); cur.clear(); }
        }
        else cur += in[i];
    }
    if (!cur.empty()) tok.push_back(cur);

    const wchar_t* monEn[] = { L"Jan", L"Feb", L"Mar", L"Apr", L"May", L"Jun",
                               L"Jul", L"Aug", L"Sep", L"Oct", L"Nov", L"Dec" };
    int mon = 0, day = 0, year = 0;
    std::wstring hms;

    for (size_t i = 0; i < tok.size(); i++)
    {
        const std::wstring& t = tok[i];
        /* 英文月份 */
        if (t.size() >= 3)
        {
            for (int m = 0; m < 12; m++)
            {
                std::wstring w(monEn[m]);
                std::wstring seg = t.substr(0, 3);
                if (lstrcmpiW(seg.c_str(), w.c_str()) == 0) { mon = m + 1; }
            }
            /* 纯数字：4 位当年，2 位当日期 */
            bool allNum = true;
            for (size_t k = 0; k < t.size(); k++)
                if (t[k] < L'0' || t[k] > L'9') { allNum = false; break; }
            if (allNum)
            {
                int v = _wtoi(t.c_str());
                if (t.size() == 4) year = v;
                else if (t.size() <= 2 && mon > 0 && day == 0) day = v;
            }
        }
        /* 时间 HH:MM[:SS] */
        size_t c1 = t.find(L':');
        if (c1 != std::wstring::npos)
        {
            std::wstring hh = t.substr(0, c1);
            std::wstring rest = t.substr(c1 + 1);
            std::wstring mm = rest, ss = L"00";
            size_t c2 = rest.find(L':');
            if (c2 != std::wstring::npos) { mm = rest.substr(0, c2); ss = rest.substr(c2 + 1); }
            if (hh.size() == 2 && (mm.size() == 2 || mm.size() == 1))
            {
                hms = hh + L":" + (mm.size() == 1 ? L"0" + mm : mm) + L":" +
                      (ss.size() == 1 ? L"0" + ss : ss);
            }
            else
            {
                /* ISO 日期里的 yyyy-MM-dd */
                std::vector<std::wstring> d;
                std::wstring c2cur;
                for (size_t k = 0; k < t.size(); k++)
                {
                    if (t[k] == L'-') { d.push_back(c2cur); c2cur.clear(); }
                    else c2cur += t[k];
                }
                d.push_back(c2cur);
                if (d.size() == 3)
                {
                    year = _wtoi(d[0].c_str());
                    mon  = _wtoi(d[1].c_str());
                    day  = _wtoi(d[2].c_str());
                }
            }
        }
        else if (t.size() == 10 && t[4] == L'-' && t[7] == L'-')
        {
            year = _wtoi(t.substr(0, 4).c_str());
            mon  = _wtoi(t.substr(5, 2).c_str());
            day  = _wtoi(t.substr(8, 2).c_str());
        }
    }

    if (year <= 0 || mon <= 0 || day <= 0) return in;
    /* 8.2.0：年份/月/日来自外部文本，先钳到合法区间再格式化（见文件末尾 NormalizeDateW 的注释） */
    if (year < 1900) year = 1900;
    if (year > 2100) year = 2100;
    if (mon > 12) mon = 12;
    if (day > 31) day = 31;

    wchar_t buf[64];
    buf[0] = 0;
    if (g_lang == LANG_EN)
    {
        /* 英文界面：2026-12-11 或 2026-12-11 14:28 */
        if (hms.empty())
            _snwprintf(buf, 63, L"%04d-%02d-%02d", year, mon, day);
        else
            _snwprintf(buf, 63, L"%04d-%02d-%02d %s", year, mon, day, hms.c_str());
        buf[63] = 0;
        return std::wstring(buf);
    }
    if (hms.empty())
        _snwprintf(buf, 63, L"%d年%d月%d日", year, mon, day);
    else
        _snwprintf(buf, 63, L"%d年%d月%d日 %s", year, mon, day, hms.c_str());
    buf[63] = 0;
    return std::wstring(buf);
}

/* 把 clamscan --version 里的英文日期（Thu Dec 10 14:26:00 2026）转成中国习惯写法 */
std::wstring NormalizeDateW(const std::wstring& in)
{
    std::wstring s = TrimW(in);
    if (s.empty()) return s;

    static const wchar_t* wd[] = { L"mon", L"tue", L"wed", L"thu", L"fri", L"sat", L"sun" };
    static const wchar_t* mo[] = { L"jan", L"feb", L"mar", L"apr", L"may", L"jun",
                                   L"jul", L"aug", L"sep", L"oct", L"nov", L"dec" };

    std::vector<std::wstring> t;
    std::wstring cur;
    for (size_t i = 0; i < s.size(); i++)
    {
        if (s[i] == L' ' || s[i] == L'\t')
        {
            if (!cur.empty()) { t.push_back(cur); cur.clear(); }
        }
        else cur += s[i];
    }
    if (!cur.empty()) t.push_back(cur);

    /* 期望形式： 星期 月 日 时:分:秒 年  */
    if (t.size() != 5) return s;

    std::wstring w0 = t[0], w1 = t[1];
    for (size_t i = 0; i < w0.size(); i++)
        if (w0[i] >= L'A' && w0[i] <= L'Z') w0[i] = (wchar_t)(w0[i] - L'A' + L'a');
    for (size_t i = 0; i < w1.size(); i++)
        if (w1[i] >= L'A' && w1[i] <= L'Z') w1[i] = (wchar_t)(w1[i] - L'A' + L'a');

    bool wdOk = false;
    for (int i = 0; i < 7; i++) if (w0 == wd[i]) wdOk = true;
    if (!wdOk) return s;

    int mon = 0;
    for (int i = 0; i < 12; i++) if (w1 == mo[i]) mon = i + 1;
    if (mon == 0) return s;

    int day = _wtoi(t[2].c_str());
    int hh = 0, mm = 0, ss = 0;
    swscanf(t[3].c_str(), L"%d:%d:%d", &hh, &mm, &ss);
    int year = _wtoi(t[4].c_str());
    if (day <= 0 || day > 31 || year <= 0) return s;
    /* 8.2.0：口径收口。以前只挡 day<=0，日志里出现 "2026-…-9999" 这种
       野值会原样搬进界面（宽度撑破/排序错乱）；年份也没上限，
       "%04d" 遇到 8 位数字会把 64 字节的 out 写满。这里统一钳到合理区间。 */
    if (year < 1900) year = 1900;
    if (year > 2100) year = 2100;
    if (hh < 0) hh = 0; if (hh > 23) hh = 23;
    if (mm < 0) mm = 0; if (mm > 59) mm = 59;

    wchar_t out[64];
    out[0] = 0;
    _snwprintf(out, 63, L"%04d-%02d-%02d %02d:%02d", year, mon, day, hh, mm);
    out[63] = 0;
    return std::wstring(out);
}
