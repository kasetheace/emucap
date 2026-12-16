package com.emucap.cappyemu;

import android.app.Activity;
import android.content.Intent;
import android.net.Uri;
import android.os.Bundle;
import android.graphics.Color;
import android.widget.*;
import android.view.ViewGroup;

public class MainActivity extends Activity {
    private int dp(int n) { return Math.round(n * getResources().getDisplayMetrics().density); }
    private void action(LinearLayout root, String title, Runnable run) {
        Button b = new Button(this);
        b.setAllCaps(false);
        b.setText(title);
        b.setTextColor(Color.WHITE);
        b.setBackgroundTintList(android.content.res.ColorStateList.valueOf(0xff26354a));
        LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(-1, dp(56));
        p.bottomMargin = dp(10);
        root.addView(b,p);
        b.setOnClickListener(v -> run.run());
    }
    @Override protected void onCreate(Bundle state) {
        super.onCreate(state);
        ScrollView scroll = new ScrollView(this);
        scroll.setBackgroundColor(0xff101722);
        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setPadding(dp(24),dp(36),dp(24),dp(24));
        scroll.addView(root);
        TextView title = new TextView(this);
        title.setText("EmuCap");
        title.setTextSize(34);
        title.setTextColor(Color.WHITE);
        root.addView(title);
        TextView subtitle = new TextView(this);
        subtitle.setText("Reverse engineering workspace\nCappyEmu • inherited engine");
        subtitle.setTextColor(0xffa8b9cd);
        subtitle.setTextSize(16);
        subtitle.setPadding(0,dp(8),0,dp(28));
        root.addView(subtitle);
        action(root,"Open emulator / record trace", () -> startActivity(new Intent(this,EnhancedNativeActivity.class)));
        action(root,"Analyze recorded trace", () -> startActivity(new Intent(this,TraceViewerActivity.class)));
        action(root,"Check for updates", () -> startActivity(new Intent(Intent.ACTION_VIEW,Uri.parse("https://github.com/kasetheace/emucap/releases/latest"))));
        action(root,"Project repository", () -> startActivity(new Intent(Intent.ACTION_VIEW,Uri.parse("https://github.com/kasetheace/emucap"))));
        setContentView(scroll);
    }
}
