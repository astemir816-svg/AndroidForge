package com.vmacro.app;

import android.app.Activity;
import android.content.ComponentName;
import android.content.Intent;
import android.graphics.Color;
import android.graphics.Typeface;
import android.os.Bundle;
import android.provider.Settings;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.SeekBar;
import android.widget.Switch;
import android.widget.TextView;
import android.widget.Toast;

public class MainActivity extends Activity {
    private static final String PREFS = "vmacro_settings";
    private static final String KEY_ENABLED = "enabled";
    private static final String KEY_RADIUS = "radius_dp";
    private TextView status;
    private Switch enabledSwitch;
    private TextView radiusLabel;

    @Override protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        buildUi();
    }

    @Override protected void onResume() {
        super.onResume();
        refreshStatus();
    }

    private void buildUi() {
        int bg = Color.rgb(14, 21, 34);
        int panel = Color.rgb(25, 35, 54);
        int white = Color.WHITE;
        int muted = Color.rgb(183, 194, 214);

        ScrollView scroll = new ScrollView(this);
        scroll.setFillViewport(true);
        scroll.setBackgroundColor(bg);
        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setPadding(dp(22), dp(28), dp(22), dp(28));
        scroll.addView(root);

        TextView title = new TextView(this);
        title.setText("Vmacro");
        title.setTextColor(white);
        title.setTextSize(34);
        title.setTypeface(Typeface.DEFAULT, Typeface.BOLD);
        root.addView(title);

        TextView subtitle = new TextView(this);
        subtitle.setText("Двойной клик в выбранной зоне");
        subtitle.setTextColor(muted);
        subtitle.setTextSize(16);
        subtitle.setPadding(0, dp(4), 0, dp(18));
        root.addView(subtitle);

        LinearLayout statusCard = card(panel);
        status = new TextView(this);
        status.setTextColor(white);
        status.setTextSize(15);
        statusCard.addView(status);
        root.addView(statusCard, margin(0, 0, 0, 14));

        Button accessibilityButton = button("Разрешить службу специальных возможностей");
        accessibilityButton.setOnClickListener(v -> startActivity(new Intent(Settings.ACTION_ACCESSIBILITY_SETTINGS)));
        root.addView(accessibilityButton, margin(0, 0, 0, 10));

        Button createButton = button("Создать зону");
        createButton.setOnClickListener(v -> {
            if (!isAccessibilityEnabled()) {
                Toast.makeText(this, "Сначала включи службу Vmacro в настройках специальных возможностей", Toast.LENGTH_LONG).show();
                startActivity(new Intent(Settings.ACTION_ACCESSIBILITY_SETTINGS));
                return;
            }
            sendBroadcast(new Intent(VmacroActions.CREATE_ZONE).setPackage(getPackageName()));
            Toast.makeText(this, "Перетащи круг и нажми ✓ сверху", Toast.LENGTH_SHORT).show();
        });
        root.addView(createButton, margin(0, 0, 0, 10));

        Button removeButton = button("Удалить зону");
        removeButton.setOnClickListener(v -> sendBroadcast(new Intent(VmacroActions.REMOVE_ZONE).setPackage(getPackageName())));
        root.addView(removeButton, margin(0, 0, 0, 18));

        LinearLayout settingsCard = card(panel);
        TextView settingsTitle = new TextView(this);
        settingsTitle.setText("Настройки зоны");
        settingsTitle.setTextColor(white);
        settingsTitle.setTextSize(18);
        settingsTitle.setTypeface(Typeface.DEFAULT, Typeface.BOLD);
        settingsCard.addView(settingsTitle);

        enabledSwitch = new Switch(this);
        enabledSwitch.setText("Двойной клик включён");
        enabledSwitch.setTextColor(white);
        enabledSwitch.setTextSize(15);
        enabledSwitch.setChecked(getSharedPreferences(PREFS, MODE_PRIVATE).getBoolean(KEY_ENABLED, true));
        enabledSwitch.setOnCheckedChangeListener((buttonView, checked) -> {
            getSharedPreferences(PREFS, MODE_PRIVATE).edit().putBoolean(KEY_ENABLED, checked).apply();
            sendBroadcast(new Intent(VmacroActions.SET_ENABLED).setPackage(getPackageName()).putExtra(VmacroActions.EXTRA_ENABLED, checked));
        });
        settingsCard.addView(enabledSwitch, margin(0, dp(14), 0, dp(12)));

        int radius = getSharedPreferences(PREFS, MODE_PRIVATE).getInt(KEY_RADIUS, 56);
        radiusLabel = new TextView(this);
        radiusLabel.setTextColor(muted);
        radiusLabel.setText("Радиус зоны: " + radius + " dp");
        radiusLabel.setTextSize(14);
        settingsCard.addView(radiusLabel);

        SeekBar radiusSeek = new SeekBar(this);
        radiusSeek.setMax(90);
        radiusSeek.setProgress(Math.max(0, Math.min(90, radius - 30)));
        radiusSeek.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
            @Override public void onProgressChanged(SeekBar seekBar, int progress, boolean fromUser) {
                int value = progress + 30;
                radiusLabel.setText("Радиус зоны: " + value + " dp");
                if (fromUser) getSharedPreferences(PREFS, MODE_PRIVATE).edit().putInt(KEY_RADIUS, value).apply();
            }
            @Override public void onStartTrackingTouch(SeekBar seekBar) { }
            @Override public void onStopTrackingTouch(SeekBar seekBar) {
                sendBroadcast(new Intent(VmacroActions.SET_RADIUS).setPackage(getPackageName())
                        .putExtra(VmacroActions.EXTRA_RADIUS, seekBar.getProgress() + 30));
            }
        });
        settingsCard.addView(radiusSeek);
        root.addView(settingsCard, margin(0, 0, 0, 18));

        TextView help = new TextView(this);
        help.setText("Как пользоваться\n1. Включи службу Vmacro в настройках Android.\n2. Нажми «Создать зону».\n3. Перетащи круг в нужное место.\n4. Нажми ✓ сверху по центру.\n5. Короткое нажатие внутри круга превратится в два нажатия.\n6. Кнопку 2× ON/OFF можно перемещать удержанием и перетаскиванием.\n\nБез Root. Vmacro не читает содержимое экрана. Android может прерывать текущий игровой жест при отправке программного касания, поэтому одновременная работа с удерживаемым пальцем зависит от устройства и игры.");
        help.setTextColor(muted);
        help.setTextSize(14);
        help.setLineSpacing(dp(3), 1f);
        root.addView(help);
        setContentView(scroll);
    }

    private void refreshStatus() {
        boolean available = isAccessibilityEnabled();
        if (status != null) {
            status.setText(available
                    ? "Служба Vmacro включена. Можно создавать зону."
                    : "Служба Vmacro выключена. Нажми кнопку ниже и включи Vmacro в списке.");
        }
        if (enabledSwitch != null) enabledSwitch.setChecked(getSharedPreferences(PREFS, MODE_PRIVATE).getBoolean(KEY_ENABLED, true));
    }

    private boolean isAccessibilityEnabled() {
        String enabled = Settings.Secure.getString(getContentResolver(), Settings.Secure.ENABLED_ACCESSIBILITY_SERVICES);
        if (enabled == null) return false;
        String component = new ComponentName(this, VmacroAccessibilityService.class).flattenToString();
        return enabled.toLowerCase().contains(component.toLowerCase());
    }

    private LinearLayout card(int color) {
        LinearLayout box = new LinearLayout(this);
        box.setOrientation(LinearLayout.VERTICAL);
        box.setPadding(dp(16), dp(16), dp(16), dp(16));
        android.graphics.drawable.GradientDrawable shape = new android.graphics.drawable.GradientDrawable();
        shape.setColor(color);
        shape.setCornerRadius(dp(18));
        box.setBackground(shape);
        return box;
    }

    private Button button(String text) {
        Button b = new Button(this);
        b.setText(text);
        b.setAllCaps(false);
        b.setTextSize(15);
        b.setTextColor(Color.WHITE);
        b.setPadding(dp(12), dp(10), dp(12), dp(10));
        b.setBackgroundTintList(android.content.res.ColorStateList.valueOf(Color.rgb(59, 104, 220)));
        return b;
    }

    private LinearLayout.LayoutParams margin(int left, int top, int right, int bottom) {
        LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        p.setMargins(left, top, right, bottom);
        return p;
    }

    private int dp(float value) { return Math.round(value * getResources().getDisplayMetrics().density); }
}
