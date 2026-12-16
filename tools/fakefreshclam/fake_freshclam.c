/* 测试用的假 freshclam：模拟真实 freshclam 的输出行，并在 update 模式下改写 daily.cld 文件头 */
#include <windows.h>
#include <stdio.h>
#include <string.h>

static void WriteDailyCld(const char* dir, const char* ver, const char* sigs)
{
    char path[MAX_PATH];
    snprintf(path, sizeof(path), "%s\\daily.cld", dir);
    FILE* f = fopen(path, "wb");
    if (!f) return;
    /* 与真实 CVD 头一致：ClamAV-VDB:时间:版本:特征数:f-level:md5:dsig:builder:stime */
    fprintf(f, "ClamAV-VDB:16 Dec 2026 10-12 +0000:%s:%s:90:", ver, sigs);
    for (int i = 0; i < 32; i++) fputc('a', f);
    fprintf(f, ":x:x:1797400000\n");
    for (int i = 0; i < 4096; i++) fputc(0, f);
    fclose(f);
}

int main(int argc, char** argv)
{
    const char* dir = NULL;
    for (int i = 1; i < argc; i++)
    {
        if (strncmp(argv[i], "--datadir=", 10) == 0) dir = argv[i] + 10;
    }

    const char* mode = getenv("FAKE_MODE");
    int fail = (mode && strcmp(mode, "fail") == 0);
    int utd  = (mode && strcmp(mode, "uptodate") == 0);

    printf("ClamAV update process started at Wed Dec 16 10:12:10 2026\n"); fflush(stdout);
    Sleep(400);

    if (utd)
    {
        printf("daily.cld database is up to date (version: 28212, sigs: 355834, f-level: 90, builder: raymman)\n"); fflush(stdout);
        Sleep(350);
        printf("main.cvd database is up to date (version: 63, sigs: 3287027, f-level: 90, builder: raymman)\n"); fflush(stdout);
        Sleep(350);
        printf("bytecode.cvd database is up to date (version: 339, sigs: 80, f-level: 90, builder: raymman)\n"); fflush(stdout);
        Sleep(250);
        printf("Database up to date (0 sigs) from database.clamav.net\n"); fflush(stdout);
        return 0;
    }

    printf("daily.cld: Downloading [==========] 100%%\n"); fflush(stdout);
    Sleep(300);
    printf("daily.cld updated (version: 28250, sigs: 355872, f-level: 90, builder: raymman)\n"); fflush(stdout);
    Sleep(400);
    if (dir) WriteDailyCld(dir, "28250", "355872");

    if (fail)
    {
        printf("ERROR: Can't download main.cvd from database.clamav.net\n"); fflush(stdout);
        return 2;
    }

    printf("main.cvd database is up to date (version: 63, sigs: 3287027, f-level: 90, builder: raymman)\n"); fflush(stdout);
    Sleep(350);
    printf("bytecode.cvd database is up to date (version: 339, sigs: 80, f-level: 90, builder: raymman)\n"); fflush(stdout);
    Sleep(250);
    printf("Database updated (38 sigs) from database.clamav.net\n"); fflush(stdout);
    return 0;
}