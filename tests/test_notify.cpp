/* test_notify.cpp —— ReadDirectoryChangesW 缓冲解析的单元测试（Linux 原生 + ASan）
   目的：把"畸形/截断缓冲"这些线上极难复现、一旦发生就崩的输入，全部在 CI 里跑一遍。
   编译：g++ -std=c++98 -fsanitize=address,undefined -g tests/test_notify.cpp -o /tmp/tn */
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <cwchar>
#include <vector>

/* ---- 在 Linux 上复刻 Windows 的那个结构（布局必须一致：4+4+4+2n）---- */
struct FakeFNI
{
    /* 注意：必须用 4 字节整型。Windows 上 DWORD 是 4 字节（LLP64），
       而 Linux 的 unsigned long 是 8 字节（LP64），直接用会让结构布局错位。 */
    unsigned int NextEntryOffset;
    unsigned int Action;
    unsigned int FileNameLength;
    wchar_t      FileName[1];
};
#define FIELD_OFFSET_FAKE 12

/* notify.h 里用的是 FIELD_OFFSET(FILE_NOTIFY_INFORMATION, FileName)，
   这里把它映射到我们的复刻结构上 */
#undef FIELD_OFFSET
#define FIELD_OFFSET(t, f) FIELD_OFFSET_FAKE
#define FILE_NOTIFY_INFORMATION FakeFNI
#include "../src/notify.h"

static int g_fail = 0;
#define CHECK(cond, msg) do { if (!(cond)) { printf("  [FAIL] %s\n", msg); g_fail++; } \
                              else printf("  [ ok ] %s\n", msg); } while (0)

/* 收集回调 */
struct Visit { unsigned long action; int chars; };
static std::vector<Visit> g_visits;
static void Collect(void* ctx, unsigned long action, const wchar_t* name, unsigned long n)
{
    (void)ctx; (void)name;
    Visit v; v.action = action; v.chars = (int)n;
    g_visits.push_back(v);
}

/* 造一条通知，返回占用字节数 */
static unsigned long PutEntry(std::vector<unsigned char>& buf, unsigned long action,
                              const wchar_t* name, unsigned long nextOffset)
{
    unsigned long start = (unsigned long)buf.size();
    unsigned long nameBytes = (unsigned long)wcslen(name) * sizeof(wchar_t);
    buf.resize(start + FIELD_OFFSET_FAKE + nameBytes);
    FakeFNI* f = (FakeFNI*)(void*)&buf[start];
    f->NextEntryOffset = nextOffset;
    f->Action = action;
    f->FileNameLength = nameBytes;
    memcpy(&buf[start + FIELD_OFFSET_FAKE], name, nameBytes);
    return start;
}

static void Reset() { g_visits.clear(); }

int main()
{
    setvbuf(stdout, NULL, _IONBF, 0);
    printf("== 1. 正常两条通知 ==\n");
    {
        std::vector<unsigned char> b;
        PutEntry(b, 1, L"a.txt", FIELD_OFFSET_FAKE + 1 * sizeof(wchar_t));   /* 会被下面修正 */
        /* 重算正确的 NextEntryOffset：指向第二条的起点 */
        unsigned long firstLen = FIELD_OFFSET_FAKE + 5 * sizeof(wchar_t);
        ((FakeFNI*)(void*)&b[0])->NextEntryOffset = firstLen;
        PutEntry(b, 3, L"dir/b.log", 0);

        Reset();
        NotifyWalkBuffer(&b[0], (unsigned long)b.size(), Collect, NULL);
        CHECK(g_visits.size() == 2, "两条都被访问");
        CHECK(g_visits.size() == 2 && g_visits[0].chars == 5, "第一条名字长度 = 5");
        CHECK(g_visits.size() == 2 && g_visits[1].action == 3, "第二条 action 透传");
    }

    printf("== 2. bytes 小于真实长度（截断到半条）==\n");
    {
        std::vector<unsigned char> b;
        PutEntry(b, 1, L"hello.txt", 0);
        Reset();
        NotifyWalkBuffer(&b[0], 10 /* 连头都不够 */, Collect, NULL);
        CHECK(g_visits.empty(), "不足一个头部时一条都不给");

        Reset();
        NotifyWalkBuffer(&b[0], FIELD_OFFSET_FAKE + 4 /* 名字被截断 */, Collect, NULL);
        CHECK(g_visits.empty(), "名字被截断时不回调");
    }

    printf("== 3. FileNameLength 撒谎（声称超出剩余缓冲）==\n");
    {
        std::vector<unsigned char> b;
        PutEntry(b, 1, L"x.txt", 0);
        ((FakeFNI*)(void*)&b[0])->FileNameLength = 0xFFFF;   /* 恶意/损坏 */
        Reset();
        NotifyWalkBuffer(&b[0], (unsigned long)b.size(), Collect, NULL);
        CHECK(g_visits.empty(), "名字长度越界时直接丢弃，不读越界");
    }

    printf("== 4. NextEntryOffset 越界 ==\n");
    {
        std::vector<unsigned char> b;
        PutEntry(b, 1, L"ok.txt", 0x7FFFFFFF);   /* 指向天外 */
        Reset();
        NotifyWalkBuffer(&b[0], (unsigned long)b.size(), Collect, NULL);
        CHECK(g_visits.size() == 1, "第一条照常回调");
        /* 关键：没有继续往下跳（否则 ASan 会直接报越界） */
    }

    printf("== 5. FileNameLength 为奇数 ==\n");
    {
        std::vector<unsigned char> b;
        PutEntry(b, 1, L"odd.txt", 0);
        ((FakeFNI*)(void*)&b[0])->FileNameLength = 7;   /* 不是 2 的倍数 */
        Reset();
        NotifyWalkBuffer(&b[0], (unsigned long)b.size(), Collect, NULL);
        /* 对齐粒度是 sizeof(wchar_t)：Windows 2 字节（7→6=3 字符），Linux 4 字节（7→4=1 字符） */
        unsigned expect = (unsigned)(7 & ~(sizeof(wchar_t) - 1)) / (unsigned)sizeof(wchar_t);
        CHECK(g_visits.size() == 1 && (unsigned)g_visits[0].chars == expect,
              "奇数长度按 wchar_t 粒度向下取整");
    }

    printf("== 6. NextEntryOffset 为 0 且名字为空 ==\n");
    {
        std::vector<unsigned char> b;
        PutEntry(b, 1, L"", 0);
        Reset();
        NotifyWalkBuffer(&b[0], (unsigned long)b.size(), Collect, NULL);
        CHECK(g_visits.size() == 1 && g_visits[0].chars == 0, "空名字也走一次回调，交给上层丢弃");
    }

    printf("== 7. 空缓冲 / NULL / 长度 0 ==\n");
    {
        Reset();
        NotifyWalkBuffer(NULL, 100, Collect, NULL);
        CHECK(g_visits.empty(), "NULL 缓冲不崩");
        unsigned char one = 0;
        NotifyWalkBuffer(&one, 0, Collect, NULL);
        CHECK(g_visits.empty(), "长度 0 不崩");
        NotifyWalkBuffer(&one, 3, Collect, NULL);
        CHECK(g_visits.empty(), "长度不足头部不崩");
    }

    printf("== 8. 环形脏数据（偏移把自己指回去）==\n");
    {
        std::vector<unsigned char> b;
        PutEntry(b, 1, L"loop", 0);
        ((FakeFNI*)(void*)&b[0])->NextEntryOffset = 0;   /* 立刻终止 */
        Reset();
        NotifyWalkBuffer(&b[0], (unsigned long)b.size(), Collect, NULL);
        CHECK(g_visits.size() == 1, "自指偏移不会死循环");
    }

    printf("\n%s（失败 %d 项）\n", g_fail ? "测试未通过" : "全部通过", g_fail);
    return g_fail ? 1 : 0;
}
