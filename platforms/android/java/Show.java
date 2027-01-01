package io.github.kodkalcor.wallpaperdesk;

import android.content.ContentResolver;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.UriPermission;
import android.content.res.AssetFileDescriptor;
import android.database.Cursor;
import android.media.MediaMetadataRetriever;
import android.net.Uri;
import android.provider.OpenableColumns;

import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.HashSet;
import java.util.Locale;
import java.util.TimeZone;

// Each Android engine gets its own immutable snapshot of the editor's last save.
final class Show {
    static final int LIMIT = 512;
    static final String KEY = "playlist";
    static final String[] MODES = {"loop", "shuffle", "once", "daily", "loop", "loop"};
    static final int DAILY = 3, THEME = 4, SIGN_IN = 5;
    static final String[] FITS = {"cover", "contain", "stretch", "center"};
    static final int[] RATES = {15, 24, 30, 60};
    static final int[] DELAYS = {1, 5, 15, 30, 60, 120, 300, 600, 1800, 3600, 0};

    static final int[] FADES = {0, 500, 1000, 2000, 3000, 5000, 8000, 10000};

    int mode, volume, rate = 2, unloadSeconds = 30, fadeMs = 5000;
    boolean gestures, syncHidden = true;
    final ArrayList<Step> steps = new ArrayList<>();

    int fadeIndex() {
        for (int i = 0; i < FADES.length; ++i) if (FADES[i] == fadeMs) return i;
        return 5;
    }

    int delayIndex() {
        for (int i = 0; i < DELAYS.length; ++i) if (DELAYS[i] == unloadSeconds) return i;
        return 3;
    }

    boolean samePlaylist(Show other) {
        if (mode != other.mode || steps.size() != other.steps.size()) return false;
        for (int i = 0; i < steps.size(); ++i) {
            Step a = steps.get(i), b = other.steps.get(i);
            if (a.video != b.video || a.fit != b.fit || a.minute != b.minute || a.seconds != b.seconds ||
                    !a.uri.equals(b.uri) || !a.name.equals(b.name)) return false;
        }
        return true;
    }

    static final class Step {
        final String uri, name;
        final boolean video;
        // Only the private playlist knows where the unscaled file came from.
        // Never derive it from a display name or send it in a .wdlist.
        private final String sourceUri, sourceName;
        int seconds, minute, fit, duration;

        Step(String location, String display, boolean movie) {
            this(location, display, movie, null, null);
        }
        private Step(String location, String display, boolean movie, String source, String label) {
            uri = location;
            name = display;
            video = movie;
            sourceUri = source;
            sourceName = label;
        }
        Step(Step other) {
            this(other.uri, other.name, other.video, other.sourceUri, other.sourceName);
            seconds = other.seconds;
            minute = other.minute;
            fit = other.fit;
            duration = other.duration;
        }
        // Header only. Run on a file worker, never on a display callback.
        int measure(Context context) {
            if (!video || duration > 0) return duration;
            try (AssetFileDescriptor fd = descriptor(context)) {
                MediaMetadataRetriever metadata = new MediaMetadataRetriever();
                try {
                    if (fd.getDeclaredLength() < 0) metadata.setDataSource(fd.getFileDescriptor());
                    else metadata.setDataSource(fd.getFileDescriptor(), fd.getStartOffset(), fd.getDeclaredLength());
                    String length = metadata.extractMetadata(MediaMetadataRetriever.METADATA_KEY_DURATION);
                    return Math.max(0, Integer.parseInt(length));
                } finally { metadata.release(); }
            } catch (IOException | RuntimeException ignored) { return 0; }
        }
        AssetFileDescriptor descriptor(Context context) throws IOException {
            AssetFileDescriptor fd = uri.isEmpty()
                    ? context.getAssets().openFd("examples/" + name)
                    : context.getContentResolver().openAssetFileDescriptor(location(context), "r");
            if (fd == null) throw new IOException("Нет доступа к файлу");
            return fd;
        }
        InputStream open(Context context) throws IOException {
            InputStream stream = uri.isEmpty()
                    ? context.getAssets().open("examples/" + name)
                    : context.getContentResolver().openInputStream(location(context));
            if (stream == null) throw new IOException("Нет доступа к файлу");
            return stream;
        }
        private Uri location(Context context) throws IOException {
            return uri.startsWith(ScaleJob.PREFIX) ? Uri.fromFile(ScaleJob.file(context, uri)) : Uri.parse(uri);
        }

        Step withVideo(Step other) {
            Step next = new Step(other);
            next.fit = fit;
            next.minute = minute;
            next.seconds = seconds;
            return next;
        }

        Step rendered(String location, String display, int length) {
            Step copy = new Step(location, display, true, hasSource() ? sourceUri : uri,
                    hasSource() ? sourceName : name);
            copy.duration = length;
            return withVideo(copy);
        }

        boolean hasSource() { return sourceUri != null; }

        // File worker only. A document can be replaced, moved or revoked while
        // the cached MP4 remains playable. Leave that MP4 selected on failure.
        Step restore(Context context) {
            if (!hasSource()) return null;
            Step original = withVideo(new Step(sourceUri, sourceName, true));
            original.duration = original.measure(context);
            return original.duration > 0 ? original : null;
        }

        private static Step read(JSONArray row) throws JSONException {
            String uri = row.getString(0), name = row.getString(1);
            boolean video = row.getBoolean(2);
            JSONArray origin = row.optJSONArray(7);
            if (video && uri.startsWith(ScaleJob.PREFIX) && origin != null &&
                    origin.opt(0) instanceof String && origin.opt(1) instanceof String) {
                String source = origin.getString(0), label = origin.getString(1);
                boolean example = source.isEmpty() && !label.contains("/") && !label.contains("\\");
                if (!label.isEmpty() && !uri.equals(source) && (example ||
                        source.startsWith("content://") || source.startsWith(ScaleJob.PREFIX)))
                    return new Step(uri, name, true, source, label);
            }
            return new Step(uri, name, video);
        }
    }

    static int local() {
        long now = System.currentTimeMillis();
        return (int)Math.floorMod(now + TimeZone.getDefault().getOffset(now), 86400000L);
    }

    static String clock(int minute) {
        return String.format(Locale.ROOT, "%02d:%02d", minute / 60, minute % 60);
    }

    long createDeck() {
        long deck = Native.allocate();
        for (Step s : steps) {
            if (!Native.add(deck, s.seconds, s.minute, s.fit)) {
                Native.dispose(deck);
                return 0;
            }
        }
        return deck;
    }

    void validate() throws IOException {
        if (steps.isEmpty()) throw new IOException("Добавьте фото или видео");
        long deck = createDeck();
        int index = Native.start(deck, mode, 1, -1, local());
        Native.dispose(deck);
        if (index < 0) throw new IOException("Задайте каждому шагу отдельное время начала");
    }

    static SharedPreferences prefs(Context context) {
        return context.getSharedPreferences("wallpaper", Context.MODE_PRIVATE);
    }

    String serialize() throws JSONException {
        JSONArray data = new JSONArray();
        for (Step s : steps) {
            JSONArray row = new JSONArray().put(s.uri).put(s.name).put(s.video)
                    .put(s.seconds).put(s.minute).put(s.fit).put(s.duration);
            if (s.hasSource()) row.put(new JSONArray().put(s.sourceUri).put(s.sourceName));
            data.put(row);
        }
        return new JSONObject().put("steps", data).put("mode", mode).put("volume", volume)
                .put("rate", rate).put("gestures", gestures).put("unloadSeconds", unloadSeconds)
                .put("fadeMs", fadeMs).put("syncHidden", syncHidden).toString();
    }

    static Show load(Context context, String saved) {
        Show result = new Show();
        if (saved == null) saved = prefs(context).getString(KEY, "");
        if (!saved.isEmpty()) {
            try {
                JSONObject json = new JSONObject(saved);
                result.mode = json.getInt("mode");
                result.volume = json.getInt("volume");
                result.rate = json.getInt("rate");
                result.gestures = json.optBoolean("gestures");
                result.syncHidden = json.optBoolean("syncHidden", true);
                result.fadeMs = json.optInt("fadeMs", 5000);
                result.fadeMs = FADES[result.fadeIndex()];
                result.unloadSeconds = json.optInt("unloadSeconds", 30);
                result.unloadSeconds = DELAYS[result.delayIndex()];
                if (result.rate < 0 || result.rate >= RATES.length ||
                        result.volume < 0 || result.volume > 100) throw new JSONException("range");
                JSONArray data = json.getJSONArray("steps");
                if (data.length() > LIMIT) throw new JSONException("size");
                for (int i = 0; i < data.length(); ++i) {
                    JSONArray row = data.getJSONArray(i);
                    Step s = Step.read(row);
                    s.seconds = row.getInt(3);
                    s.minute = row.getInt(4);
                    s.fit = row.getInt(5);
                    s.duration = s.video ? Math.max(0, row.optInt(6)) : 0;
                    if (s.minute < 0 || s.minute >= 1440 || s.seconds < 0 || s.seconds > 86400 ||
                            s.fit < 0 || s.fit >= FITS.length) throw new JSONException("step");
                    result.steps.add(s);
                }
                if (result.mode >= 0 && result.mode < MODES.length) return result;
            } catch (JSONException ignored) {}
        }
        result = new Show();
        try { result.example(context, "Tour"); } catch (IOException ignored) {}
        return result;
    }

    HashSet<String> documents() {
        HashSet<String> keep = new HashSet<>();
        for (Step step : steps) {
            if (step.uri.startsWith("content://")) keep.add(step.uri);
            if (step.hasSource() && step.sourceUri.startsWith("content://")) keep.add(step.sourceUri);
        }
        return keep;
    }

    void releaseUnused(Context context) {
        HashSet<String> keep = documents();
        ContentResolver resolver = context.getContentResolver();
        for (UriPermission old : resolver.getPersistedUriPermissions()) {
            if (!keep.contains(old.getUri().toString())) {
                // Include any write mode offered by the picker in an older version.
                try { resolver.releasePersistableUriPermission(old.getUri(),
                        Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_WRITE_URI_PERMISSION); }
                catch (SecurityException ignored) {}
            }
        }
    }

    static Step document(Context context, Uri uri) throws IOException {
        ContentResolver resolver = context.getContentResolver();
        if (!"content".equals(uri.getScheme())) throw new IOException("Выберите локальный файл");
        String name = null;
        try (Cursor c = resolver.query(uri, new String[]{OpenableColumns.DISPLAY_NAME}, null, null, null)) {
            if (c != null && c.moveToFirst()) name = c.getString(0);
        }
        if (name == null || name.isEmpty() || name.length() > 1024) throw new IOException("Нет имени файла");
        String mime = resolver.getType(uri);
        if (mime == null || (!mime.startsWith("image/") && !mime.startsWith("video/")))
            throw new IOException("Нужно выбрать фото или видео");
        resolver.takePersistableUriPermission(uri, Intent.FLAG_GRANT_READ_URI_PERMISSION);
        // On Android 9 an offered persistable mode can remain active even
        // without a persisted grant. Keep only the read access we requested.
        try { resolver.releasePersistableUriPermission(uri, Intent.FLAG_GRANT_WRITE_URI_PERMISSION); }
        catch (SecurityException ignored) {}
        Step step = new Step(uri.toString(), name, mime.startsWith("video/"));
        step.duration = step.measure(context);
        return step;
    }

    private static HashMap<String, Step> names(ArrayList<Step> list) throws IOException {
        HashMap<String, Step> map = new HashMap<>();
        for (Step s : list) {
            Step earlier = map.put(s.name, s);
            if (earlier != null && !earlier.uri.equals(s.uri))
                throw new IOException("Разные файлы с одним именем — " + s.name);
        }
        return map;
    }

    void example(Context context, String title) throws IOException {
        try (InputStream input = context.getAssets().open("examples/" + title + ".wdlist")) {
            read(context, input, true);
        }
    }

    void read(Context context, InputStream input, boolean bundled) throws IOException {
        if (input == null) throw new IOException("Не удалось открыть список");
        ByteArrayOutputStream data = new ByteArrayOutputStream();
        byte[] chunk = new byte[8192];
        for (int n; (n = input.read(chunk)) != -1;) {
            if (data.size() + n > 4194304) throw new IOException("Предел размера списка — 4 МиБ");
            data.write(chunk, 0, n);
        }
        byte[][] rows = Native.parse(data.toByteArray());
        if (rows == null) throw new IOException("Проверьте формат .wdlist и время шагов");
        HashMap<String, Step> available = bundled ? new HashMap<>() : names(steps);
        for (String file : context.getAssets().list("examples")) {
            if (file.endsWith(".png") || file.endsWith(".mp4"))
                available.putIfAbsent(file, new Step("", file, file.endsWith(".mp4")));
        }
        ArrayList<Step> parsed = new ArrayList<>();
        for (int i = 1; i < rows.length; ++i) {
            String[] fields = new String(rows[i], StandardCharsets.UTF_8).split("\t", 4);
            String path = fields[3].replace('\\', '/');
            String name = path.substring(path.lastIndexOf('/') + 1);
            Step source = available.get(name);
            if (source == null) throw new IOException("Сначала добавьте файл «" + name + "»");
            Step s = new Step(source);
            s.seconds = Integer.parseInt(fields[0]);
            s.minute = Integer.parseInt(fields[1]);
            s.fit = Integer.parseInt(fields[2]);
            parsed.add(s);
        }
        mode = Integer.parseInt(new String(rows[0], StandardCharsets.UTF_8));
        steps.clear();
        steps.addAll(parsed);
    }

    byte[] export() throws IOException {
        validate();
        names(steps);
        StringBuilder text = new StringBuilder("WallpaperDesk/1\t").append(MODES[mode]).append('\n');
        if (mode == THEME) text.append("# WallpaperDesk:theme\n");
        if (mode == SIGN_IN) text.append("# WallpaperDesk:signin\n");
        for (Step s : steps) {
            if (s.name.matches("(?s).*[\\p{Cntrl}/\\\\].*") || s.name.equals(".") || s.name.equals(".."))
                throw new IOException("Неподходящее имя файла");
            text.append(s.seconds).append('\t').append(clock(s.minute)).append('\t')
                    .append(FITS[s.fit]).append('\t').append(s.name).append('\n');
        }
        byte[] bytes = text.toString().getBytes(StandardCharsets.UTF_8);
        if (Native.parse(bytes) == null) throw new IOException("Проверьте имена файлов");
        return bytes;
    }
}
