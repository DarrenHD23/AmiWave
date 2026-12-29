/* AmiWave desktop on macOS: the open-files panel */
#import <Cocoa/Cocoa.h>

int aw_choose_files(void (*add)(const char *utf8_path))
{
    int n = 0;
    @autoreleasepool {
        NSOpenPanel *p = [NSOpenPanel openPanel];
        [p setCanChooseFiles:YES];
        [p setCanChooseDirectories:NO];
        [p setAllowsMultipleSelection:YES];
        [p setTitle:@"Open MP3 files"];
        if ([p runModal] == NSModalResponseOK) {
            for (NSURL *u in [p URLs]) {
                const char *s = [[u path] UTF8String];
                if (s) { add(s); n++; }
            }
        }
    }
    return n;
}
