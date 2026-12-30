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

#if defined(__ANDROID__) || (defined(__APPLE__) && TARGET_OS_IPHONE)
/* Phones have no file chooser here: "Open files" adds every MP3 in the
   music folders (Android: Music and Download; iOS: AmiWave's own folder
   in the Files app, where music can be copied in) */
static int scan_cmp(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

static int scan_dir(const char *dir, int depth, void (*add)(const char *), int count)
{
    DIR *d = opendir(dir);
    struct dirent *e;
    char *names[512];
    int n = 0, i;
    if (!d) return count;
    while ((e = readdir(d)) != NULL && n < 512) {
        if (e->d_name[0] == '.' || !strcmp(e->d_name, "Android")) continue;
        names[n] = strdup(e->d_name);
        if (names[n]) n++;
    }
    closedir(d);
    qsort(names, (size_t)n, sizeof(names[0]), scan_cmp);
    for (i = 0; i < n; i++) {
        char p[2048];
        struct stat st;
        long l = (long)strlen(names[i]);
        snprintf(p, sizeof(p), "%s/%s", dir, names[i]);
        if (count < 3000 && stat(p, &st) == 0) {
            if (S_ISDIR(st.st_mode)) { if (depth < 5) count = scan_dir(p, depth + 1, add, count); }
            else if (l > 4 && (!aw_strnicmp(names[i] + l - 4, ".mp3", 4) || !aw_strnicmp(names[i] + l - 4, ".mp2", 4))) {
                add(p);
                count++;
            }
        }
        free(names[i]);
    }
    return count;
}

#ifdef __ANDROID__
static void (*aw_android_add)(const char *);
static void android_got(const char *uri, const char *name)
{
    char l1[AW_STR];
    aw_utf8_to_latin1(l1, (const unsigned char *)name, (long)strlen(name), sizeof(l1));
    aw_choose_name = l1[0] ? l1 : NULL;
    aw_android_add(uri);
    aw_choose_name = NULL;
}
#endif

int aw_choose_files(void (*add)(const char *utf8_path))
{
    int n = 0;
#ifdef __ANDROID__
    {   /* Android's media library: what it has found in Music, Download
           and everywhere else in shared storage */
        if (!aw_android_has_audio_permission()) {
            SDL_AndroidRequestPermission(SDL_GetAndroidSDKVersion() >= 33 ? "android.permission.READ_MEDIA_AUDIO"
                                                                           : "android.permission.READ_EXTERNAL_STORAGE");
            if (!aw_android_has_audio_permission()) return -1;
        }
        aw_android_add = add;
        n = aw_android_list_audio(android_got);
    }
#else
    char docs[1024];
    const char *home = getenv("HOME");
    snprintf(docs, sizeof(docs), "%s/Documents", home ? home : ".");
    n = scan_dir(docs, 0, add, n);
#endif
    return n;
}
#endif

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
