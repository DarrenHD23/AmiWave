/*
 * AmiWave desktop: the parts each system does its own way - choosing
 * files to open and listing a folder. Paths are UTF-8 everywhere.
 * (macOS: the file panel is in dmac.m; listing is POSIX here.)
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "aw.h"
#ifdef __APPLE__
#include <TargetConditionals.h>
#endif

const char *aw_choose_name;

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commdlg.h>

static void to_utf8(char *out, int size, const wchar_t *w)
{
    if (!WideCharToMultiByte(CP_UTF8, 0, w, -1, out, size, NULL, NULL)) out[0] = 0;
}

int aw_choose_files(void (*add)(const char *utf8_path))
{
    static wchar_t buf[65536];
    OPENFILENAMEW of;
    int n = 0;
    memset(&of, 0, sizeof(of));
    buf[0] = 0;
    of.lStructSize = sizeof(of);
    of.lpstrFilter = L"MP3 files and playlists\0*.mp3;*.mp2;*.mpga;*.m3u;*.pls\0All files\0*.*\0";
    of.lpstrFile = buf;
    of.nMaxFile = sizeof(buf) / sizeof(buf[0]);
    of.lpstrTitle = L"Open MP3 files";
    of.Flags = OFN_ALLOWMULTISELECT | OFN_EXPLORER | OFN_FILEMUSTEXIST | OFN_HIDEREADONLY;
    if (!GetOpenFileNameW(&of)) return 0;
    {
        wchar_t *dir = buf, *f = buf + wcslen(buf) + 1;
        char u[4096];
        if (!*f) { to_utf8(u, sizeof(u), dir); add(u); return 1; }
        for (; *f; f += wcslen(f) + 1) {
            wchar_t full[2048];
            _snwprintf(full, 2047, L"%ls\\%ls", dir, f);
            full[2047] = 0;
            to_utf8(u, sizeof(u), full);
            add(u);
            n++;
        }
    }
    return n;
}

int aw_list_dir(const char *dir, void (*found)(const char *name, int is_dir))
{
    wchar_t wd[1200];
    WIN32_FIND_DATAW fd;
    HANDLE h;
    char u[1024];
    int n = 0;
    if (!MultiByteToWideChar(CP_UTF8, 0, dir, -1, wd, 1190)) return 0;
    wcscat(wd, L"\\*");
    h = FindFirstFileW(wd, &fd);
    if (h == INVALID_HANDLE_VALUE) return 0;
    do {
        to_utf8(u, sizeof(u), fd.cFileName);
        if (u[0] && u[0] != '.') { found(u, (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0); n++; }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return n;
}

#else
#include <dirent.h>
#include <sys/stat.h>

int aw_list_dir(const char *dir, void (*found)(const char *name, int is_dir))
{
    DIR *d = opendir(dir);
    struct dirent *e;
    int n = 0;
    if (!d) return 0;
    while ((e = readdir(d)) != NULL) {
        char p[2048];
        struct stat st;
        if (e->d_name[0] == '.') continue;
        snprintf(p, sizeof(p), "%s/%s", dir, e->d_name);
        found(e->d_name, stat(p, &st) == 0 && S_ISDIR(st.st_mode));
        n++;
    }
    closedir(d);
    return n;
}


#if !defined(__APPLE__) && !defined(__ANDROID__)
/* Linux and the like: zenity or kdialog, when there */
int aw_choose_files(void (*add)(const char *utf8_path))
{
    static const char *const cmds[] = {
        "zenity --file-selection --multiple --separator='\n' --title='Open MP3 files' "
        "--file-filter='MP3 files | *.mp3 *.MP3 *.mp2 *.m3u *.pls' --file-filter='All files | *' 2>/dev/null",
        "kdialog --getopenfilename --multiple --separate-output . 'MP3 files (*.mp3 *.mp2 *.m3u *.pls)' 2>/dev/null",
        NULL
    };
    int i, n = 0;
    for (i = 0; cmds[i] && !n; i++) {
        FILE *f = popen(cmds[i], "r");
        char line[4096];
        if (!f) continue;
        while (fgets(line, sizeof(line), f)) {
            long l = (long)strlen(line);
            while (l && (line[l - 1] == '\n' || line[l - 1] == '\r')) line[--l] = 0;
            if (l) { add(line); n++; }
        }
        pclose(f);
    }
    return n;
}
#endif
#endif
