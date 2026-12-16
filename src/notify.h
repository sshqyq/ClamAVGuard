/* notify.h : 一次 ReadDirectoryChangesW 结果的解析（纯逻辑，可脱离 Windows 单测）
   ---------------------------------------------------------------------------
   7.6.7：把"按偏移遍历内核缓冲"的部分从 rtprotect.cpp 里抽出来，
   原因有两个：
     1) 这段逻辑以前无条件信任 NextEntryOffset / FileNameLength，畸形缓冲会越界读；
        抽成独立函数后可以带 ASan 在 Linux 上跑单元测试（tests/test_notify.cpp）；
     2) 解析与"入队"解耦，解析器只负责"有哪几条通知"，副作用交给回调。
   约束：C++98，不依赖任何 Windows 运行时（只用 FILE_NOTIFY_INFORMATION 这个结构）。 */
#ifndef CLAMV_NOTIFY_H
#define CLAMV_NOTIFY_H

/* 访问回调：nameChars 是名字的字符数（已按 2 字节对齐并保证落在缓冲内） */
typedef void (*NotifyVisitFn)(void* ctx, unsigned long action,
                              const wchar_t* name, unsigned long nameChars);

/* 遍历 buf 中长度为 bytes 的通知结果。任何越界/截断都就地停止，
   已解析出的条目照常回调 —— 宁可漏一条通知，也不能读越界。 */
static void NotifyWalkBuffer(const unsigned char* buf, unsigned long bytes,
                             NotifyVisitFn fn, void* ctx)
{
    if (!buf || bytes == 0 || !fn) return;

    const unsigned long hdrLen = (unsigned long)FIELD_OFFSET(FILE_NOTIFY_INFORMATION, FileName);
    unsigned long off = 0;

    while (off + hdrLen <= bytes)
    {
        const FILE_NOTIFY_INFORMATION* fni =
            (const FILE_NOTIFY_INFORMATION*)(const void*)(buf + off);

        unsigned long nameBytes = (unsigned long)fni->FileNameLength;
        nameBytes &= ~(unsigned long)(sizeof(wchar_t) - 1);      /* 必须 2 字节对齐 */
        if (nameBytes > bytes - off - hdrLen) break;             /* 名字被截断 */

        fn(ctx, (unsigned long)fni->Action, fni->FileName, nameBytes / sizeof(wchar_t));

        if (fni->NextEntryOffset == 0) break;
        if ((unsigned long)fni->NextEntryOffset > bytes - off) break;  /* 偏移越界 */
        off += (unsigned long)fni->NextEntryOffset;
    }
}

#endif /* CLAMV_NOTIFY_H */
