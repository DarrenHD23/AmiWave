/* AmiWave on Android: the music library and content:// files, through
   AmiWaveActivity's Java methods */
#ifdef __ANDROID__
#include <jni.h>
#include <stdio.h>
#include <string.h>
#include "aw.h"

static jclass act_class(JNIEnv *env, jobject *act)
{
    *act = (jobject)SDL_AndroidGetActivity();
    return *act ? (*env)->GetObjectClass(env, *act) : NULL;
}

int aw_android_has_audio_permission(void)
{
    JNIEnv *env = (JNIEnv *)SDL_AndroidGetJNIEnv();
    jobject act;
    jclass c = act_class(env, &act);
    jmethodID m;
    int ok = 0;
    if (!c) return 0;
    m = (*env)->GetStaticMethodID(env, c, "hasAudioPermission", "()Z");
    if (m) ok = (*env)->CallStaticBooleanMethod(env, c, m) ? 1 : 0;
    if ((*env)->ExceptionCheck(env)) { (*env)->ExceptionClear(env); ok = 0; }
    (*env)->DeleteLocalRef(env, c);
    (*env)->DeleteLocalRef(env, act);
    return ok;
}

/* each MP3 Android knows of: add(uri, name) */
int aw_android_list_audio(void (*add)(const char *uri, const char *name))
{
    JNIEnv *env = (JNIEnv *)SDL_AndroidGetJNIEnv();
    jobject act;
    jclass c = act_class(env, &act);
    jmethodID m;
    jobjectArray arr;
    int i, n = 0, len;
    if (!c) return 0;
    m = (*env)->GetStaticMethodID(env, c, "listAudio", "()[Ljava/lang/String;");
    arr = m ? (jobjectArray)(*env)->CallStaticObjectMethod(env, c, m) : NULL;
    if ((*env)->ExceptionCheck(env)) { (*env)->ExceptionClear(env); arr = NULL; }
    if (arr) {
        len = (*env)->GetArrayLength(env, arr);
        for (i = 0; i < len; i++) {
            jstring s = (jstring)(*env)->GetObjectArrayElement(env, arr, i);
            const char *u = s ? (*env)->GetStringUTFChars(env, s, NULL) : NULL;
            if (u) {
                char line[2048], *tab;
                aw_strlcpy(line, u, sizeof(line));
                tab = strchr(line, '\t');
                if (tab) *tab++ = 0;
                add(line, tab ? tab : "");
                n++;
                (*env)->ReleaseStringUTFChars(env, s, u);
            }
            if (s) (*env)->DeleteLocalRef(env, s);
        }
        (*env)->DeleteLocalRef(env, arr);
    }
    (*env)->DeleteLocalRef(env, c);
    (*env)->DeleteLocalRef(env, act);
    return n;
}

/* a content:// address opened for reading */
SDL_RWops *aw_android_open(const char *uri)
{
    JNIEnv *env = (JNIEnv *)SDL_AndroidGetJNIEnv();
    jobject act;
    jclass c = act_class(env, &act);
    jmethodID m;
    jstring js;
    int fd = -1;
    FILE *f;
    if (!c) return NULL;
    m = (*env)->GetStaticMethodID(env, c, "openFd", "(Ljava/lang/String;)I");
    js = (*env)->NewStringUTF(env, uri);
    if (m && js) fd = (*env)->CallStaticIntMethod(env, c, m, js);
    if ((*env)->ExceptionCheck(env)) { (*env)->ExceptionClear(env); fd = -1; }
    if (js) (*env)->DeleteLocalRef(env, js);
    (*env)->DeleteLocalRef(env, c);
    (*env)->DeleteLocalRef(env, act);
    if (fd < 0) return NULL;
    f = fdopen(fd, "rb");
    if (!f) return NULL;
    return SDL_RWFromFP(f, SDL_TRUE);
}
#endif
