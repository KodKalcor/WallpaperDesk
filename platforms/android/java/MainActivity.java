package io.github.kodkalcor.wallpaperdesk;

import android.app.Activity;
import android.app.AlertDialog;
import android.app.TimePickerDialog;
import android.app.WallpaperInfo;
import android.app.WallpaperManager;
import android.content.ClipData;
import android.content.ComponentName;
import android.content.Intent;
import android.content.res.ColorStateList;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.ColorDrawable;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.RippleDrawable;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.text.InputType;
import android.text.TextUtils;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowInsets;
import android.widget.AdapterView;
import android.widget.ArrayAdapter;
import android.widget.BaseAdapter;
import android.widget.Button;
import android.widget.EditText;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ListView;
import android.widget.SeekBar;
import android.widget.Spinner;
import android.widget.Switch;
import android.widget.TextView;
import android.widget.Toast;

import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.util.ArrayList;

public final class MainActivity extends Activity {
    private static final int ADD = 1, OPEN = 2, SAVE = 3, VIDEO = 4;
    private static final int INK = 0xff17294a, DIM = 0xff546683, BLUE = 0xff2356db;
    private static final int FOG = 0xfff3f6fb, SKY = 0xffe6efff, WHITE = Color.WHITE;
    private static final int FULL = -1, AUTO = -2;
    private static final String[] ORDERS = {"По кругу", "Перемешать", "Один проход", "По часам", "По теме", "Вход в Windows"};
    private static final String[] SCALES = {"Заполнить", "Вписать", "Растянуть", "По центру"};
    private final Rows rows = new Rows();
    private final Pictures pictures = new Pictures();
    private ImageView hero;
    private boolean wide;
    private float listWidth, playbackWidth;
    private Show show;
    private Updates updates;
    private ListView list;
    private TextView title, hint, volume;
    private Spinner order, speed, delay, transition;
    private Switch gestures, syncHidden;
    private SeekBar slider;
    private Button apply;
    private boolean busy;
    private ScaleJob processing;
    private Show.Step exportVideo;

    private int dp(int value) { return Math.round(value * getResources().getDisplayMetrics().density); }
    private LinearLayout group(boolean horizontal) {
        LinearLayout box = new LinearLayout(this);
        box.setOrientation(horizontal ? LinearLayout.HORIZONTAL : LinearLayout.VERTICAL);
        box.setGravity(Gravity.CENTER_VERTICAL);
        return box;
    }
    private LinearLayout.LayoutParams weight() { return new LinearLayout.LayoutParams(0, AUTO, 1); }
    private void pad(View v, int x, int y) { v.setPadding(dp(x), dp(y), dp(x), dp(y)); }
    private GradientDrawable color(int shade, int corner) {
        GradientDrawable shape = new GradientDrawable();
        shape.setColor(shade);
        shape.setCornerRadius(dp(corner));
        return shape;
    }
    private TextView text(String value, int size, int shade, boolean medium) {
        TextView view = new TextView(this);
        view.setText(value);
        view.setTextSize(size);
        view.setTextColor(shade);
        if (medium) view.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));
        return view;
    }
    private Button button(String value, boolean primary, Runnable action) {
        Button b = new Button(this);
        b.setAllCaps(false);
        b.setMinWidth(0);
        b.setMinimumWidth(0);
        b.setMinHeight(dp(46));
        b.setStateListAnimator(null);
        b.setText(value);
        b.setTextColor(primary ? WHITE : BLUE);
        b.setTextSize(14);
        b.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));
        b.setOnFocusChangeListener((v, focused) -> {
            b.setTextColor(focused || primary ? WHITE : BLUE);
            b.setBackground(new RippleDrawable(ColorStateList.valueOf(0x3019376f),
                    color(focused ? INK : primary ? BLUE : SKY, 13), null));
        });
        b.setBackground(new RippleDrawable(ColorStateList.valueOf(0x3019376f),
                color(primary ? BLUE : SKY, 13), null));
        pad(b, 5, 6);
        b.setOnClickListener(v -> { if (!busy) action.run(); });
        return b;
    }
    private Spinner spinner(String[] labels) {
        Spinner spin = new Spinner(this, Spinner.MODE_DROPDOWN);
        ArrayAdapter<String> adapter = new ArrayAdapter<>(this,
                android.R.layout.simple_spinner_item, labels);
        adapter.setDropDownViewResource(android.R.layout.simple_spinner_dropdown_item);
        spin.setAdapter(adapter);
        spin.setMinimumHeight(dp(46));
        return spin;
    }
    private View gap() { return new View(this); }
    private void message(String value) { Toast.makeText(this, value, Toast.LENGTH_LONG).show(); }
    private void actions(LinearLayout row, View... children) {
        for (View child : children) {
            if (row.getChildCount() != 0) row.addView(gap(), dp(7), 1);
            row.addView(child, weight());
        }
    }

    @Override public void onCreate(Bundle state) {
        super.onCreate(state);
        updates = new Updates(this);
        String draft = state == null ? null : state.getString("draft");
        show = Show.load(this, draft);
        android.content.res.Configuration config = getResources().getConfiguration();
        wide = config.screenWidthDp >= 760 && config.screenHeightDp >= 440;
        int panelWidth = wide ? Math.min(426, config.screenWidthDp * 2 / 5) : config.screenWidthDp;
        float scale = Math.max(1f, config.fontScale);
        listWidth = ((wide ? config.screenWidthDp - panelWidth : config.screenWidthDp) - 32) / scale;
        playbackWidth = (panelWidth - 32) / scale;
        LinearLayout root = group(false);
        root.setBackgroundColor(FOG);
        if (Build.VERSION.SDK_INT >= 35) {
            root.setOnApplyWindowInsetsListener((view, insets) -> {
                android.graphics.Insets bars = insets.getInsets(WindowInsets.Type.systemBars()
                        | WindowInsets.Type.displayCutout());
                view.setPadding(bars.left, bars.top, bars.right, bars.bottom);
                return insets;
            });
        }
        list = new ListView(this);
        list.setItemsCanFocus(true);
        list.setDivider(new ColorDrawable(FOG));
        list.setDividerHeight(dp(4));
        list.setPadding(dp(16), 0, dp(16), 0);
        list.addHeaderView(header(), null, false);
        if (!wide) list.addFooterView(footer(), null, false);
        list.setAdapter(rows);
        list.setOnItemClickListener((parent, view, position, id) -> {
            int index = position - list.getHeaderViewsCount();
            if (!busy && index >= 0 && index < show.steps.size()) edit(index);
        });
        LinearLayout body = wide ? group(true) : root;
        if (wide) {
            root.addView(body, FULL, FULL);
            body.addView(list, new LinearLayout.LayoutParams(0, FULL, 1));
        } else root.addView(list, new LinearLayout.LayoutParams(FULL, 0, 1));
        LinearLayout base = group(false);
        base.setBackgroundColor(wide ? FOG : WHITE);
        pad(base, 16, wide ? 18 : 10);
        if (wide) {
            android.widget.ScrollView scroll = new android.widget.ScrollView(this);
            scroll.addView(footer());
            base.addView(scroll, new LinearLayout.LayoutParams(FULL, 0, 1));
        }
        apply = button(playbackWidth < 257 ? "Применить" : "Применить обои", true, this::save);
        apply.setContentDescription("Применить обои");
        apply.setTextSize(16);
        boolean stack = playbackWidth < 175;
        LinearLayout playback = group(!stack);
        Button preview = button("Просмотр", false, this::preview);
        preview.setMinHeight(dp(50));
        apply.setMinHeight(dp(50));
        if (stack) {
            playback.addView(preview, FULL, AUTO);
            playback.addView(gap(), 1, dp(7));
            playback.addView(apply, FULL, AUTO);
        } else {
            int share = playbackWidth < 230 ? 44 : 40;
            playback.addView(preview, new LinearLayout.LayoutParams(0, AUTO, share));
            playback.addView(gap(), dp(9), 1);
            playback.addView(apply, new LinearLayout.LayoutParams(0, AUTO, 100 - share));
        }
        base.addView(playback, FULL, AUTO);
        if (wide) body.addView(base, dp(panelWidth), FULL);
        else root.addView(base, FULL, AUTO);
        setContentView(root);
        refresh();
        if (state != null) list.setSelection(state.getInt("scroll"));
    }

    @Override protected void onResume() {
        super.onResume();
        updates.resume();
    }

    @Override protected void onPause() {
        updates.pause();
        super.onPause();
    }

    @Override public void onDestroy() {
        if (processing != null) processing.cancelled = true;
        pictures.close();
        if (isFinishing()) {
            try { Show.load(this, null).releaseUnused(this); }
            catch (RuntimeException ignored) {}
        }
        super.onDestroy();
    }

    private ImageView picture(int radius) {
        ImageView view = new ImageView(this);
        view.setBackground(color(SKY, radius));
        view.setScaleType(ImageView.ScaleType.CENTER_CROP);
        view.setClipToOutline(true);
        view.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO);
        return view;
    }

    @Override protected void onSaveInstanceState(Bundle state) {
        super.onSaveInstanceState(state);
        sync();
        try {
            String draft = show.serialize();
            if (draft.length() <= 180000) state.putString("draft", draft);
        } catch (org.json.JSONException ignored) {}
        state.putInt("scroll", list.getFirstVisiblePosition());
    }

    private View header() {
        LinearLayout box = group(false);
        LinearLayout brand = group(true);
        brand.setPadding(0, dp(18), 0, dp(14));
        ImageView mark = new ImageView(this);
        mark.setImageResource(R.drawable.mark);
        brand.addView(mark, dp(42), dp(42));
        brand.addView(gap(), dp(9), 1);
        TextView name = text("WallpaperDesk", 23, INK, true);
        name.setMaxLines(1);
        name.setAutoSizeTextTypeUniformWithConfiguration(14, 23, 1, android.util.TypedValue.COMPLEX_UNIT_SP);
        brand.addView(name, weight());
        Button files = button("Файл", false, this::files);
        boolean twoRows = listWidth < 263;
        if (!twoRows) brand.addView(files, dp(72), AUTO);
        box.addView(brand);
        LinearLayout toolbar = group(true);
        Button add = button(listWidth < 309 ? "Добавить" : "＋ Добавить", true, () -> choose(ADD));
        Button examples = button("Примеры", false, this::examples);
        Button clear = button("Очистить", false, this::clear);
        if (twoRows) {
            actions(toolbar, add, files);
            box.addView(toolbar);
            box.addView(gap(), 1, dp(7));
            toolbar = group(true);
            actions(toolbar, examples, clear);
        } else actions(toolbar, add, examples, clear);
        box.addView(toolbar);
        box.addView(gap(), 1, dp(16));
        boolean split = listWidth < 300;
        LinearLayout options = group(!split);
        title = text("", 18, INK, true);
        if (split) options.addView(title, FULL, AUTO);
        else options.addView(title, weight());
        order = spinner(ORDERS);
        order.setContentDescription("Порядок показа");
        order.setOnItemSelectedListener(new AdapterView.OnItemSelectedListener() {
            @Override public void onNothingSelected(AdapterView<?> v) {}
            @Override public void onItemSelected(AdapterView<?> v, View child, int index, long id) {
                if (index == 3 && show.mode != index) {
                    boolean[] taken = new boolean[1440];
                    boolean overlap = false;
                    for (Show.Step item : show.steps) {
                        if (taken[item.minute]) overlap = true;
                        taken[item.minute] = true;
                    }
                    if (overlap) {
                        for (int i = 0; i < show.steps.size(); i++)
                            show.steps.get(i).minute = i * 1440 / show.steps.size();
                        message("Одинаковые времена заменены равными интервалами суток");
                    }
                }
                show.mode = index;
                update();
            }
        });
        options.addView(order, split ? FULL : AUTO, AUTO);
        box.addView(options);
        hint = text("", 13, DIM, false);
        hint.setPadding(0, 0, 0, dp(10));
        box.addView(hint);
        return box;
    }

    private View setting(String name, View value, int width) {
        boolean stack = playbackWidth < 245;
        LinearLayout line = group(!stack);
        TextView label = text(name, 15, INK, true);
        if (stack) {
            line.setPadding(0, dp(10), 0, dp(4));
            line.addView(label, FULL, AUTO);
            line.addView(value, FULL, AUTO);
        } else {
            line.addView(label, weight());
            line.addView(value, width, AUTO);
        }
        return line;
    }

    private View footer() {
        LinearLayout box = group(false);
        if (wide) {
            hero = picture(18);
            hero.setOnClickListener(v -> { if (!busy) preview(); });
            box.addView(hero, FULL, dp(Math.min(220, getResources().getConfiguration().screenWidthDp / 5)));
        }
        box.addView(gap(), 1, dp(18));
        box.addView(text(playbackWidth < 175 ? "Показ и звук" : "Воспроизведение", 18, INK, true));
        box.addView(gap(), 1, dp(10));
        LinearLayout panel = group(false);
        pad(panel, 15, 14);
        panel.setBackground(color(WHITE, 16));
        volume = text("", 15, BLUE, true);
        panel.addView(setting("Громкость видео", volume, AUTO));
        slider = new SeekBar(this);
        slider.setMax(100);
        slider.setContentDescription("Громкость видео");
        slider.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
            @Override public void onProgressChanged(SeekBar s, int progress, boolean user) {
                show.volume = progress;
                audioLabel();
            }
            @Override public void onStartTrackingTouch(SeekBar s) {}
            @Override public void onStopTrackingTouch(SeekBar s) {}
        });
        panel.addView(slider, FULL, dp(46));
        panel.addView(text("Звук работает на видимом рабочем столе, если система разрешила воспроизведение.", 13, DIM, false));
        speed = spinner(new String[]{"15", "24", "30", "60"});
        speed.setContentDescription("Лимит кадров в секунду");
        panel.addView(setting("Лимит кадров/с", speed, dp(96)));
        String[] times = new String[Show.DELAYS.length];
        for (int i = 0; i < times.length; ++i) {
            int seconds = Show.DELAYS[i];
            times[i] = seconds == 0 ? "Никогда" : seconds % 60 == 0 ? seconds / 60 + " мин" : seconds + " с";
        }
        transition = spinner(new String[]{"Выкл.", "0,5 с", "1 с", "2 с", "3 с", "5 с", "8 с", "10 с"});
        transition.setContentDescription("Наложение изображения и звука между сценами");
        panel.addView(setting("Плавный переход", transition, dp(122)));
        delay = spinner(times);
        delay.setContentDescription("Время до выгрузки скрытых обоев");
        panel.addView(setting("Выгрузка при скрытии", delay, dp(122)));
        syncHidden = new Switch(this);
        syncHidden.setText("Учитывать время, пока обои скрыты");
        syncHidden.setTextColor(INK);
        syncHidden.setTextSize(14);
        syncHidden.setMinHeight(dp(48));
        panel.addView(syncHidden);
        gestures = new Switch(this);
        gestures.setText("Двойное касание меняет фон");
        gestures.setTextColor(INK);
        gestures.setTextSize(14);
        gestures.setMinHeight(dp(44));
        panel.addView(gestures);
        box.addView(panel);
        box.addView(gap(), 1, dp(12));
        Button about = button("О программе", false, updates::about);
        Button update = button("Обновления", false, updates::settings);
        if (playbackWidth < 220) {
            box.addView(about, FULL, AUTO);
            box.addView(gap(), 1, dp(7));
            box.addView(update, FULL, AUTO);
        } else {
            LinearLayout links = group(true);
            actions(links, about, update);
            box.addView(links);
        }
        TextView credits = text("Разработчик — KodKalcor\nИздатель — VARNETH INTERACTIVE", 12, DIM, false);
        credits.setGravity(Gravity.CENTER);
        pad(credits, 0, 19);
        box.addView(credits, FULL, AUTO);
        return box;
    }

    private void audioLabel() { volume.setText(show.volume == 0 ? "Выкл." : show.volume + " %"); }
    private void sync() {
        show.rate = speed.getSelectedItemPosition();
        int fadeIndex = transition.getSelectedItemPosition();
        if (fadeIndex >= 0) show.fadeMs = Show.FADES[fadeIndex];
        int selected = delay.getSelectedItemPosition();
        if (selected >= 0) show.unloadSeconds = Show.DELAYS[selected];
        show.mode = order.getSelectedItemPosition();
        show.gestures = gestures.isChecked();
        show.syncHidden = syncHidden.isChecked();
        show.volume = slider.getProgress();
    }
    private void refresh() {
        order.setSelection(show.mode);
        speed.setSelection(show.rate);
        delay.setSelection(show.delayIndex());
        transition.setSelection(show.fadeIndex());
        slider.setProgress(show.volume);
        gestures.setChecked(show.gestures);
        syncHidden.setChecked(show.syncHidden);
        audioLabel();
        update();
    }
    private void update() {
        title.setText("Плейлист · " + show.steps.size());
        hint.setText(show.steps.isEmpty() ? "Выберите локальные фото и видео или откройте примеры."
                : show.mode == Show.THEME ? "Светлая тема включает первый шаг, тёмная — второй. Остальные доступны вручную."
                : show.mode == Show.SIGN_IN ? "При входе в Windows меняется один шаг. На Android действует цикл."
                : show.mode == 3 ? "Нажмите на шаг, чтобы задать время начала."
                : "Нажмите на шаг, чтобы изменить показ и порядок.");
        if (hero != null) {
            hero.setVisibility(show.steps.isEmpty() ? View.GONE : View.VISIBLE);
            if (!show.steps.isEmpty()) pictures.bind(hero, show.steps.get(0), true);
        }
        rows.notifyDataSetChanged();
    }

    private final class Rows extends BaseAdapter {
        @Override public int getCount() { return show.steps.size(); }
        @Override public Object getItem(int i) { return show.steps.get(i); }
        @Override public long getItemId(int i) { return i; }
        @Override public View getView(int i, View reuse, ViewGroup parent) {
            Show.Step s = show.steps.get(i);
            LinearLayout row;
            if (reuse == null) {
                row = group(true);
                pad(row, 10, 9);
                row.setBackground(new RippleDrawable(ColorStateList.valueOf(0x222356db), color(WHITE, 14), null));
                TextView number = text("", 14, BLUE, true);
                number.setGravity(Gravity.CENTER);
                row.addView(number, dp(28), dp(34));
                row.addView(gap(), dp(8), 1);
                row.addView(picture(8), dp(wide ? 84 : 62), dp(48));
                LinearLayout details = group(false);
                pad(details, 12, 0);
                TextView label = text("", 15, INK, true);
                label.setSingleLine(true);
                label.setEllipsize(TextUtils.TruncateAt.MIDDLE);
                details.addView(label, FULL, AUTO);
                TextView sub = text("", 13, DIM, false);
                details.addView(sub);
                row.addView(details, weight());
                row.addView(text("›", 24, DIM, false));
                row.setTag(new TextView[]{number, label, sub});
            } else row = (LinearLayout)reuse;
            TextView[] fields = (TextView[])row.getTag();
            fields[0].setText(String.valueOf(i + 1));
            pictures.bind((ImageView)row.getChildAt(2), s, false);
            fields[0].setTextColor(s.video ? 0xff6142bc : BLUE);
            fields[1].setText(s.name);
            String span = show.mode == Show.THEME ? (i == 0 ? "Светлая тема" : i == 1 ? "Тёмная тема" : "Вручную")
                    : show.mode == 3 ? Show.clock(s.minute)
                    : s.seconds > 0 ? s.seconds + " с" : s.video ? "До конца" : "60 с";
            fields[2].setText((s.video ? "Видео" : "Фото") + "  ·  " + span + "  ·  " + SCALES[s.fit]);
            return row;
        }
    }

    private void edit(int index) {
        sync();
        Show.Step s = new Show.Step(show.steps.get(index));
        if (hero != null) pictures.bind(hero, s, true);
        LinearLayout form = group(false);
        android.widget.ScrollView scroll = new android.widget.ScrollView(this);
        scroll.addView(form);
        AlertDialog dialog = new AlertDialog.Builder(this).setTitle("Настройка шага")
                .setView(scroll).setNegativeButton("Отмена", null)
                .setPositiveButton("Готово", null).create();
        pad(form, 20, 7);
        ImageView preview = picture(12);
        form.addView(preview, FULL, dp(132));
        pictures.bind(preview, s, true);
        form.addView(gap(), 1, dp(10));
        TextView name = text(s.name, 16, INK, true);
        name.setMaxLines(2);
        name.setEllipsize(TextUtils.TruncateAt.MIDDLE);
        form.addView(name);
        form.addView(gap(), 1, dp(12));
        Show.Step[] selected = {s};
        Spinner fit = spinner(SCALES);
        fit.setSelection(s.fit);
        if (s.video) {
            Button export = button("Сохранить MP4 в файлы", false, () -> {
                exportVideo = selected[0];
                choose(VIDEO);
            });
            export.setVisibility(s.uri.startsWith(ScaleJob.PREFIX) ? View.VISIBLE : View.GONE);
            String scaleLabel = "Апскейл видео", restoreLabel = "Вернуть исходное видео";
            Button enlarge = button(s.hasSource() ? restoreLabel : scaleLabel, false, () -> {});
            java.util.function.Consumer<Show.Step> select = result -> {
                selected[0] = result;
                name.setText(result.name);
                pictures.bind(preview, result, true);
                enlarge.setText(result.hasSource() ? restoreLabel : scaleLabel);
                export.setVisibility(result.uri.startsWith(ScaleJob.PREFIX) ? View.VISIBLE : View.GONE);
            };
            enlarge.setOnClickListener(v -> {
                if (busy) return;
                Show.Step current = selected[0];
                if (!current.hasSource()) {
                    upscale(current, fit.getSelectedItemPosition(), select);
                    return;
                }
                Button done = dialog.getButton(AlertDialog.BUTTON_POSITIVE);
                done.setEnabled(false);
                enlarge.setEnabled(false);
                enlarge.setText("Проверка исходника…");
                export.setEnabled(false);
                new Thread(() -> {
                    Show.Step original = current.restore(getApplicationContext());
                    runOnUiThread(() -> {
                        if (isDestroyed() || !dialog.isShowing()) return;
                        done.setEnabled(true);
                        enlarge.setEnabled(true);
                        export.setEnabled(true);
                        if (original != null) select.accept(original);
                        else {
                            enlarge.setText(restoreLabel);
                            message("Не удалось открыть исходное видео. В шаге осталась копия.");
                        }
                    });
                }, "WallpaperDesk video source").start();
            });
            form.addView(enlarge, FULL, AUTO);
            form.addView(export, FULL, AUTO);
            form.addView(gap(), 1, dp(12));
        }
        EditText seconds = new EditText(this);
        if (show.mode == 3) {
            form.addView(text("Начало по местному времени", 14, DIM, false));
            Button time = button(Show.clock(s.minute), false, () -> {});
            time.setOnClickListener(v -> new TimePickerDialog(this, (picker, h, m) -> {
                s.minute = h * 60 + m;
                time.setText(Show.clock(s.minute));
            }, s.minute / 60, s.minute % 60, true).show());
            form.addView(time, FULL, AUTO);
        } else if (show.mode == Show.THEME) {
            form.addView(text(index == 0 ? "Светлая тема" : index == 1 ? "Тёмная тема" : "Вручную", 14, DIM, false));
        } else {
            form.addView(text("Длительность, с · 0–86 400", 14, DIM, false));
            seconds.setInputType(InputType.TYPE_CLASS_NUMBER);
            seconds.setSingleLine(true);
            seconds.setText(String.valueOf(s.seconds));
            seconds.setSelectAllOnFocus(true);
            form.addView(seconds, FULL, AUTO);
            form.addView(text(s.video ? "0 — до конца видео" : "0 — одна минута", 13, DIM, false));
        }
        form.addView(gap(), 1, dp(12));
        LinearLayout scale = group(true);
        scale.addView(text("Масштаб", 14, DIM, false), weight());
        scale.addView(fit);
        form.addView(scale);
        LinearLayout moves = group(true);
        LinearLayout position = group(true);
        TextView label = text("", 15, INK, true);
        label.setGravity(Gravity.CENTER);
        label.setText((index + 1) + " / " + show.steps.size());
        int[] target = {index};
        actions(position, button("↑ Выше", false, () -> {
            target[0] = Math.max(0, target[0] - 1);
            label.setText((target[0] + 1) + " / " + show.steps.size());
        }), label, button("↓ Ниже", false, () -> {
            target[0] = Math.min(show.steps.size() - 1, target[0] + 1);
            label.setText((target[0] + 1) + " / " + show.steps.size());
        }));
        form.addView(position);
        form.addView(gap(), 1, dp(10));
        form.addView(moves);
        actions(moves, button("Повторить", false, () -> {
            if (show.steps.size() >= Show.LIMIT) { message("В списке уже 512 шагов"); return; }
            Show.Step copy = new Show.Step(show.steps.get(index));
            copy.minute = freeMinute((copy.minute + 1) % 1440, show.steps);
            show.steps.add(index + 1, copy);
            update();
            dialog.dismiss();
        }), button("Удалить", false, () -> {
            show.steps.remove(index);
            update();
            dialog.dismiss();
        }));
        dialog.setOnShowListener(ignored -> dialog.getButton(AlertDialog.BUTTON_POSITIVE)
                .setOnClickListener(v -> {
                    if (show.mode != 3 && show.mode != Show.THEME) {
                        try { s.seconds = Integer.parseInt(seconds.getText().toString()); }
                        catch (NumberFormatException e) { s.seconds = -1; }
                        if (s.seconds < 0 || s.seconds > 86400) {
                            seconds.setError("Укажите число от 0 до 86 400");
                            return;
                        }
                    }
                    s.fit = fit.getSelectedItemPosition();
                    show.steps.remove(index);
                    show.steps.add(target[0], selected[0] == s ? s : s.withVideo(selected[0]));
                    update();
                    dialog.dismiss();
                }));
        dialog.show();
    }

    private void compare(Show.Step source, int size, Spinner original, boolean fixed) {
        if (processing != null) { message("Дождитесь остановки обработки"); return; }
        LinearLayout form = group(false);
        pad(form, 16, 8);
        LinearLayout titles = group(true);
        TextView right = text("После фильтра", 14, INK, true);
        right.setGravity(Gravity.END);
        actions(titles, text("До фильтра", 14, INK, true), right);
        form.addView(titles);
        form.addView(gap(), 1, dp(6));
        SeekBar boundary = new SeekBar(this);
        ScaleView picture = new ScaleView(this, boundary);
        int height = getResources().getConfiguration().screenHeightDp;
        form.addView(picture, FULL, dp(Math.max(144, Math.min(400, height * 2 / 5))));
        form.addView(boundary, FULL, dp(44));
        TextView state = text("Получаем кадр…", 13, DIM, false);
        android.widget.CheckBox zoom = new android.widget.CheckBox(this);
        zoom.setText("1:1");
        zoom.setTextColor(INK);
        zoom.setContentDescription("Показать фрагмент в натуральную величину");
        zoom.setOnCheckedChangeListener((box, on) -> picture.naturalSize(on));
        LinearLayout info = group(true);
        info.addView(state, weight());
        info.addView(zoom);
        form.addView(info);
        Spinner point = spinner(new String[]{"Начало · 15 %", "Середина · 50 %", "Конец · 85 %"});
        Spinner detail = spinner(ScaleJob.DETAILS);
        point.setSelection(1);
        detail.setSelection(original.getSelectedItemPosition());
        form.addView(point, FULL, AUTO);
        form.addView(detail, FULL, AUTO);
        android.widget.ScrollView scroll = new android.widget.ScrollView(this);
        scroll.addView(form);
        AlertDialog dialog = new AlertDialog.Builder(this).setTitle("Сравнение кадра")
                .setView(scroll).setNegativeButton("Отмена", null)
                .setPositiveButton("Готово", (d, i) -> {
                    if (!fixed) original.setSelection(detail.getSelectedItemPosition());
                }).create();
        dialog.setCanceledOnTouchOutside(false);
        dialog.setOnDismissListener(d -> {
            if (processing != null) processing.cancelled = true;
            picture.show(null);
        });
        dialog.show();
        int width = getResources().getConfiguration().screenWidthDp;
        if (width > 540 && dialog.getWindow() != null)
            dialog.getWindow().setLayout(dp(Math.min(800, width - 32)), AUTO);
        Button ok = dialog.getButton(AlertDialog.BUTTON_POSITIVE);
        class Request implements AdapterView.OnItemSelectedListener {
            int last = -1, mode = -1;
            @Override public void onNothingSelected(AdapterView<?> list) {}
            @Override public void onItemSelected(AdapterView<?> list, View row, int i, long id) { start(); }
            void start() {
                int sample = point.getSelectedItemPosition(), sharpness = detail.getSelectedItemPosition();
                if (processing != null || sample < 0 || sharpness < 0 || !dialog.isShowing() ||
                        (last == sample && mode == sharpness)) return;
                last = sample;
                mode = sharpness;
                ScaleJob job = new ScaleJob();
                processing = job;
                point.setEnabled(false);
                detail.setEnabled(false);
                zoom.setEnabled(false);
                ok.setEnabled(false);
                picture.show(null);
                state.setText("Получаем кадр…");
                state.setTextColor(DIM);
                new Thread(() -> {
                    android.os.Process.setThreadPriority(android.os.Process.THREAD_PRIORITY_BACKGROUND);
                    ScaleJob.Frame sampleFrame = null;
                    String problem = null;
                    try { sampleFrame = job.preview(getApplicationContext(), source, size, sharpness, sample); }
                    catch (IOException e) { problem = e.getMessage(); }
                    ScaleJob.Frame frame = sampleFrame;
                    String error = problem;
                    runOnUiThread(() -> {
                        if (processing == job) processing = null;
                        if (job.cancelled || isDestroyed() || !dialog.isShowing()) return;
                        point.setEnabled(true);
                        detail.setEnabled(!fixed);
                        if (frame == null) {
                            state.setTextColor(0xff9c302a);
                            state.setText(error == null ? "Выберите другой момент видео" : error);
                            return;
                        }
                        boolean turn = frame.rotation % 180 != 0;
                        String wh = turn ? job.height + "×" + job.width : job.width + "×" + job.height;
                        long seconds = frame.timeUs / 1000000;
                        String pattern = width < 410 ? "%s  ·  %d:%02d,%03d  ·  До сжатия" :
                                "%s   ·   %d:%02d,%03d   ·   До сжатия H.264";
                        state.setText(String.format(java.util.Locale.getDefault(), pattern, wh,
                                seconds / 60, seconds % 60, frame.timeUs / 1000 % 1000));
                        picture.show(frame);
                        zoom.setEnabled(true);
                        ok.setEnabled(true);
                    });
                }, "WallpaperDesk video preview").start();
            }
        }
        Request request = new Request();
        point.setOnItemSelectedListener(request);
        detail.setOnItemSelectedListener(request);
        request.start();
    }

    @SuppressWarnings("deprecation")
    private android.graphics.Point wallpaperSize() {
        // The wallpaper covers the full screen even when the editor runs
        // in a smaller window or system bars reduce the usable area.
        if (Build.VERSION.SDK_INT >= 30) {
            android.graphics.Rect r = getWindowManager().getMaximumWindowMetrics().getBounds();
            return new android.graphics.Point(r.width(), r.height());
        }
        android.graphics.Point size = new android.graphics.Point();
        getWindowManager().getDefaultDisplay().getRealSize(size);
        return size;
    }

    private void upscale(Show.Step source, int fit, java.util.function.Consumer<Show.Step> accept) {
        if (processing != null) { message("Дождитесь остановки обработки"); return; }
        android.graphics.Point display = wallpaperSize();
        LinearLayout form = group(false);
        pad(form, 20, 10);
        TextView name = text(source.name, 16, INK, true);
        name.setMaxLines(2);
        name.setEllipsize(TextUtils.TruncateAt.MIDDLE);
        form.addView(name);
        form.addView(gap(), 1, dp(8));
        form.addView(text("Размер копии", 14, DIM, false));
        Spinner target = spinner(new String[]{"Проверка форматов…"}), detail = spinner(ScaleJob.DETAILS);
        target.setEnabled(false);
        detail.setSelection(1);
        form.addView(target, FULL, AUTO);
        TextView estimate = text("", 13, DIM, false);
        form.addView(estimate);
        form.addView(gap(), 1, dp(8));
        form.addView(text("Резкость", 14, DIM, false));
        form.addView(detail, FULL, AUTO);
        TextView note = text("Обработка пройдёт на устройстве. Исходник останется без изменений. " +
                "Копия MP4 займёт место в памяти приложения. Для звука нужна дорожка AAC.", 14, DIM, false);
        form.addView(note);
        android.widget.ProgressBar gauge = new android.widget.ProgressBar(this, null,
                android.R.attr.progressBarStyleHorizontal);
        gauge.setMax(1000);
        gauge.setVisibility(View.GONE);
        form.addView(gauge, FULL, dp(24));
        form.addView(gap(), 1, dp(10));
        Button preview = button("Сравнить кадр", false, () -> {});
        preview.setEnabled(false);
        form.addView(preview, FULL, AUTO);
        form.addView(gap(), 1, dp(7));
        Button action = button("Создать копию", true, () -> {});
        action.setEnabled(false);
        form.addView(action, FULL, AUTO);
        android.widget.ScrollView scroll = new android.widget.ScrollView(this);
        scroll.addView(form);
        AlertDialog dialog = new AlertDialog.Builder(this).setTitle("Апскейл видео")
                .setView(scroll).setNegativeButton("Отмена", null).create();
        dialog.setCanceledOnTouchOutside(false);
        dialog.setOnDismissListener(ignored -> { if (processing != null) processing.cancelled = true; });
        Show.Step[] ready = new Show.Step[1];
        ArrayList<Integer> available = new ArrayList<>();
        preview.setOnClickListener(v -> {
            int selection = target.getSelectedItemPosition();
            if (selection >= 0 && selection < available.size())
                compare(source, available.get(selection), detail, ready[0] != null);
        });
        new Thread(() -> {
            ArrayList<String> labels = new ArrayList<>();
            ArrayList<String> estimates = new ArrayList<>();
            ArrayList<Integer> ids = new ArrayList<>();
            int preferred = 0;
            String problem = "На устройстве нет подходящего размера для увеличения этого видео.";
            try {
                ScaleJob.Option[] choices = ScaleJob.options(getApplicationContext(), source, display.x, display.y, fit);
                for (int i = 0; i < choices.length; ++i) if (choices[i] != null) {
                    labels.add(choices[i].title);
                    String tip = choices[i].advice;
                    if (tip != null) preferred = ids.size();
                    estimates.add((tip == null ? "Около " : tip + " · около ") + choices[i].mib + " МиБ");
                    ids.add(i);
                }
            } catch (IOException e) { problem = e.getMessage(); }
            String error = problem;
            int initial = preferred;
            runOnUiThread(() -> {
                if (isDestroyed() || !dialog.isShowing()) return;
                if (ids.isEmpty()) {
                    note.setText(error);
                    note.setTextColor(0xff9c302a);
                    labels.add("Недоступно");
                    detail.setEnabled(false);
                    preview.setVisibility(View.GONE);
                    action.setVisibility(View.GONE);
                }
                available.addAll(ids);
                ArrayAdapter<String> adapter = new ArrayAdapter<>(this,
                        android.R.layout.simple_spinner_item, labels);
                adapter.setDropDownViewResource(android.R.layout.simple_spinner_dropdown_item);
                target.setAdapter(adapter);
                target.setSelection(initial);
                target.setOnItemSelectedListener(new AdapterView.OnItemSelectedListener() {
                    @Override public void onItemSelected(AdapterView<?> list, View row, int i, long id) {
                        if (i >= 0 && i < estimates.size()) estimate.setText(estimates.get(i));
                    }
                    @Override public void onNothingSelected(AdapterView<?> list) { estimate.setText(""); }
                });
                if (!estimates.isEmpty()) estimate.setText(estimates.get(initial));
                target.setEnabled(!ids.isEmpty());
                action.setEnabled(!ids.isEmpty());
                preview.setEnabled(!ids.isEmpty());
            });
        }, "WallpaperDesk video capabilities").start();
        action.setOnClickListener(v -> {
            if (ready[0] != null) {
                accept.accept(ready[0]);
                dialog.dismiss();
                return;
            }
            if (processing != null) { message("Дождитесь остановки обработки"); return; }
            int size = available.get(target.getSelectedItemPosition()), sharpness = detail.getSelectedItemPosition();
            ScaleJob job = new ScaleJob();
            processing = job;
            preview.setEnabled(false);
            target.setEnabled(false);
            detail.setEnabled(false);
            gauge.setVisibility(View.VISIBLE);
            action.setVisibility(View.GONE);
            note.setTextColor(DIM);
            Runnable tick = new Runnable() {
                @Override public void run() {
                    if (processing != job || job.cancelled || !dialog.isShowing()) return;
                    note.setText(job.stage + " · " + job.progress / 10 + " %");
                    gauge.setProgress(job.progress);
                    note.postDelayed(this, 160);
                }
            };
            tick.run();
            new Thread(() -> {
                android.os.Process.setThreadPriority(android.os.Process.THREAD_PRIORITY_BACKGROUND);
                Show.Step result = null;
                String problem = null;
                try { result = job.run(getApplicationContext(), source, size, sharpness); }
                catch (IOException e) { problem = e.getMessage(); }
                Show.Step copy = result;
                String error = problem;
                runOnUiThread(() -> {
                    if (processing == job) processing = null;
                    note.removeCallbacks(tick);
                    if (job.cancelled || isDestroyed() || !dialog.isShowing()) return;
                    gauge.setVisibility(View.GONE);
                    action.setVisibility(View.VISIBLE);
                    preview.setEnabled(true);
                    if (copy == null) {
                        target.setEnabled(true);
                        detail.setEnabled(true);
                        note.setTextColor(0xff9c302a);
                        note.setText(error == null ? "Не удалось создать копию" : error);
                    } else {
                        ready[0] = copy;
                        note.setText((job.cached ? "Найдена готовая копия" : "Копия готова") + "\n" + copy.name);
                        action.setText("Использовать в шаге");
                    }
                });
            }, "WallpaperDesk video export").start();
        });
        dialog.show();
    }

    private static int freeMinute(int start, ArrayList<Show.Step> set) {
        boolean[] used = new boolean[1440];
        for (Show.Step step : set) used[step.minute] = true;
        while (used[start]) start = (start + 1) % 1440;
        return start;
    }

    private void clear() {
        if (show.steps.isEmpty()) return;
        new AlertDialog.Builder(this).setTitle("Очистить плейлист?")
                .setMessage("Исходные файлы останутся на устройстве.")
                .setNegativeButton("Отмена", null)
                .setPositiveButton("Очистить", (d, w) -> { show.steps.clear(); update(); }).show();
    }

    private void examples() {
        sync();
        new AlertDialog.Builder(this).setTitle("Заменить текущий список")
                .setItems(new String[]{"Знакомство · 6 шагов", "Времена дня · по часам"}, (d, i) -> {
                    try {
                        show.example(this, i == 0 ? "Tour" : "Day");
                        refresh();
                    } catch (IOException e) { message(e.getMessage()); }
                }).show();
    }

    private void files() {
        sync();
        new AlertDialog.Builder(this).setTitle("Файл плейлиста")
                .setItems(new String[]{"Открыть .wdlist", "Сохранить .wdlist", "Как перенести плейлист"}, (d, i) -> {
                    if (i == 0) choose(OPEN);
                    else if (i == 1) {
                        try { show.export(); choose(SAVE); }
                        catch (IOException e) { message(e.getMessage()); }
                    } else new AlertDialog.Builder(this).setTitle("Перенос плейлиста").setMessage(
                            "Скопируйте на устройство файл .wdlist и сами обои. Нажмите «Добавить», выберите все нужные фото и видео. Затем откройте .wdlist. Шаги связываются по имени файла.\n\nВ файле плейлиста нет самих медиа и системных адресов.")
                            .setPositiveButton("Понятно", null).show();
                }).show();
    }

    private void choose(int request) {
        Intent intent = new Intent(request == SAVE || request == VIDEO ?
                Intent.ACTION_CREATE_DOCUMENT : Intent.ACTION_OPEN_DOCUMENT);
        intent.addCategory(Intent.CATEGORY_OPENABLE);
        intent.setType(request == VIDEO ? "video/mp4" : request == SAVE ? "application/octet-stream" : "*/*");
        intent.putExtra(Intent.EXTRA_LOCAL_ONLY, true);
        if (request == ADD) {
            intent.putExtra(Intent.EXTRA_MIME_TYPES, new String[]{"image/*", "video/*"});
            intent.putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true);
            intent.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION);
        } else if (request == SAVE) intent.putExtra(Intent.EXTRA_TITLE, "WallpaperDesk.wdlist");
        else if (request == VIDEO) intent.putExtra(Intent.EXTRA_TITLE, exportVideo.name);
        try { startActivityForResult(intent, request); }
        catch (android.content.ActivityNotFoundException e) { message("Установите системный выбор файлов"); }
    }

    @Override public void onActivityResult(int request, int code, Intent data) {
        super.onActivityResult(request, code, data);
        Show.Step media = exportVideo;
        if (request == VIDEO) exportVideo = null;
        if (code != RESULT_OK || data == null || busy) return;
        if (request == VIDEO && media == null) { message("Откройте копию ещё раз"); return; }
        sync();
        final String snapshot;
        try { snapshot = show.serialize(); } catch (org.json.JSONException e) { return; }
        busy = true;
        apply.setText("Работа с файлами…");
        new Thread(() -> {
            try {
                Show copy = Show.load(this, snapshot);
                if (request == ADD) {
                    ClipData many = data.getClipData();
                    int count = many == null ? 1 : many.getItemCount();
                    if (count + copy.steps.size() > Show.LIMIT) throw new IOException("Предел — 512 шагов");
                    for (int i = 0; i < count; ++i) {
                        Uri uri = many == null ? data.getData() : many.getItemAt(i).getUri();
                        if (uri == null) throw new IOException("Не удалось открыть выбранный файл");
                        Show.Step step = Show.document(this, uri);
                        step.minute = freeMinute((copy.steps.size() * 60) % 1440, copy.steps);
                        copy.steps.add(step);
                    }
                } else if (data.getData() == null) throw new IOException("Файл не выбран");
                else if (request == OPEN) {
                    try (InputStream input = getContentResolver().openInputStream(data.getData())) {
                        copy.read(this, input, false);
                    }
                } else if (request == VIDEO) {
                    try (InputStream source = media.open(this);
                         OutputStream output = getContentResolver().openOutputStream(data.getData(), "wt")) {
                        if (output == null) throw new IOException("Нет доступа к файлу");
                        byte[] buffer = new byte[128 * 1024];
                        for (int n; (n = source.read(buffer)) > 0;) output.write(buffer, 0, n);
                    }
                } else if (request == SAVE) {
                    byte[] content = copy.export();
                    try (OutputStream output = getContentResolver().openOutputStream(data.getData(), "wt")) {
                        if (output == null) throw new IOException("Нет доступа к файлу");
                        output.write(content);
                    }
                }
                runOnUiThread(() -> {
                    if (isDestroyed()) return;
                    if (request == VIDEO) message("Копия MP4 сохранена");
                    else if (request == SAVE) message("Плейлист сохранён");
                    else {
                        sync();
                        copy.rate = show.rate;
                        copy.unloadSeconds = show.unloadSeconds;
                        copy.fadeMs = show.fadeMs;
                        copy.syncHidden = show.syncHidden;
                        copy.volume = show.volume;
                        copy.gestures = show.gestures;
                        if (request == ADD) copy.mode = show.mode;
                        show = copy;
                        refresh();
                    }
                });
            } catch (IOException | RuntimeException e) {
                String error = e instanceof IOException ? e.getMessage() : "Проверьте доступ к выбранным файлам";
                runOnUiThread(() -> message(error));
            } finally {
                runOnUiThread(() -> { busy = false; apply.setText("Применить обои"); });
            }
        }, "WallpaperDesk files").start();
    }

    private void preview() {
        sync();
        try {
            show.validate();
            Show.prefs(this).edit().putString(PreviewActivity.DRAFT, show.serialize()).apply();
            startActivity(new Intent(this, PreviewActivity.class));
        } catch (IOException e) { message(e.getMessage()); }
        catch (org.json.JSONException | RuntimeException e) { message("Просмотр недоступен"); }
    }

    private void save() {
        sync();
        try {
            show.validate();
            Show.prefs(this).edit().putString(Show.KEY, show.serialize()).apply();
            show.releaseUnused(this);
        } catch (IOException e) { message(e.getMessage()); return; }
        catch (org.json.JSONException | RuntimeException e) { message("Не удалось сохранить настройки"); return; }

        ComponentName service = new ComponentName(this, DeskService.class);
        try {
            WallpaperManager manager = WallpaperManager.getInstance(this);
            WallpaperInfo current = manager.getWallpaperInfo();
            if (current != null && service.equals(current.getComponent())) {
                message("Настройки обоев сохранены");
                return;
            }
        } catch (RuntimeException ignored) {}
        try {
            startActivity(new Intent(WallpaperManager.ACTION_CHANGE_LIVE_WALLPAPER)
                    .putExtra(WallpaperManager.EXTRA_LIVE_WALLPAPER_COMPONENT, service));
        } catch (RuntimeException unavailable) {
            try { startActivity(new Intent(WallpaperManager.ACTION_LIVE_WALLPAPER_CHOOSER)); }
            catch (RuntimeException missing) {
                message("Плейлист сохранён. На этом устройстве нет системного выбора живых обоев.");
            }
        }
    }
}
