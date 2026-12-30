package io.github.darrenhd23.amiwave;

import android.Manifest;
import android.content.ContentResolver;
import android.content.ContentUris;
import android.content.Context;
import android.content.pm.PackageManager;
import android.database.Cursor;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.ParcelFileDescriptor;
import android.provider.MediaStore;
import android.view.WindowManager;
import java.util.ArrayList;
import org.libsdl.app.SDL;
import org.libsdl.app.SDLActivity;

/* AmiWave on Android: SDL runs the C program (desktop/dmain.c). The C side
   calls these to find the music Android knows about and to open it: files
   in shared storage are read through Android's media library (content://),
   since apps can't simply list folders there any more. */
public class AmiWaveActivity extends SDLActivity {
    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
    }

    static String audioPermission() {
        return Build.VERSION.SDK_INT >= 33 ? "android.permission.READ_MEDIA_AUDIO"
                                           : Manifest.permission.READ_EXTERNAL_STORAGE;
    }

    public static boolean hasAudioPermission() {
        Context c = SDL.getContext();
        if (c == null) return false;
        if (Build.VERSION.SDK_INT < 23) return true;
        return c.checkSelfPermission(audioPermission()) == PackageManager.PERMISSION_GRANTED;
    }

    /* every MP3 in Android's media library: "content uri \t name" */
    public static String[] listAudio() {
        ArrayList<String> out = new ArrayList<>();
        Context c = SDL.getContext();
        if (c == null) return new String[0];
        Uri base = MediaStore.Audio.Media.EXTERNAL_CONTENT_URI;
        String[] proj = { MediaStore.Audio.Media._ID, MediaStore.Audio.Media.TITLE,
                          MediaStore.Audio.Media.ARTIST, MediaStore.Audio.Media.DISPLAY_NAME,
                          MediaStore.Audio.Media.MIME_TYPE };
        Cursor q = null;
        try {
            q = c.getContentResolver().query(base, proj, null, null,
                    MediaStore.Audio.Media.ARTIST + " COLLATE NOCASE, " + MediaStore.Audio.Media.TITLE + " COLLATE NOCASE");
            if (q == null) return new String[0];
            while (q.moveToNext() && out.size() < 5000) {
                String disp = q.getString(3), mime = q.getString(4);
                boolean mp3 = (mime != null && (mime.equals("audio/mpeg") || mime.equals("audio/mp3")))
                           || (disp != null && (disp.toLowerCase().endsWith(".mp3") || disp.toLowerCase().endsWith(".mp2")));
                if (!mp3) continue;
                String title = q.getString(1), artist = q.getString(2), name;
                if (artist != null && artist.length() > 0 && !artist.equals("<unknown>") && title != null && title.length() > 0)
                    name = artist + " - " + title;
                else if (title != null && title.length() > 0) name = title;
                else name = disp != null ? disp : "";
                Uri u = ContentUris.withAppendedId(base, q.getLong(0));
                out.add(u.toString() + "\t" + name.replace('\t', ' ').replace('\n', ' '));
            }
        } catch (Exception e) {
            // no permission or no media library: nothing found
        } finally {
            if (q != null) q.close();
        }
        return out.toArray(new String[0]);
    }

    /* a file descriptor for a content:// address, or -1 */
    public static int openFd(String uri) {
        try {
            ContentResolver r = SDL.getContext().getContentResolver();
            ParcelFileDescriptor p = r.openFileDescriptor(Uri.parse(uri), "r");
            return p == null ? -1 : p.detachFd();
        } catch (Exception e) {
            return -1;
        }
    }
}
