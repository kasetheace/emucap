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
    private void checkUpdates() {
        Toast.makeText(this,"Checking releases…",Toast.LENGTH_SHORT).show();
        new Thread(() -> {
            try {
                java.net.HttpURLConnection conn = (java.net.HttpURLConnection)new java.net.URL("https://api.github.com/repos/kasetheace/emucap/releases/latest").openConnection();
                conn.setConnectTimeout(15000);
                conn.setReadTimeout(15000);
                conn.setRequestProperty("Accept","application/vnd.github+json");
                org.json.JSONObject release;
                try (java.util.Scanner scanner = new java.util.Scanner(conn.getInputStream(),"UTF-8").useDelimiter("\\A")) {
                    release = new org.json.JSONObject(scanner.next());
                } finally { conn.disconnect(); }
                String tag = release.getString("tag_name");
                String current = getPackageManager().getPackageInfo(getPackageName(),0).versionName;
                String[] a = tag.replaceFirst("^v","").split("\\.");
                String[] b = current.replaceFirst("^v","").split("\\.");
                int cmp = 0;
                for(int i=0;i<Math.max(a.length,b.length);i++) {
                    int x=i<a.length?Integer.parseInt(a[i]):0;
                    int y=i<b.length?Integer.parseInt(b[i]):0;
                    if(x!=y){cmp=Integer.compare(x,y);break;}
                }
                if(cmp<=0){runOnUiThread(() -> Toast.makeText(this,"Already up to date",Toast.LENGTH_LONG).show());return;}
                org.json.JSONArray assets=release.getJSONArray("assets");
                String url=null;
                for(int i=0;i<assets.length();i++){
                    org.json.JSONObject asset=assets.getJSONObject(i);
                    if(asset.getString("name").endsWith("-release.apk")){url=asset.getString("browser_download_url");break;}
                }
                if(url==null) throw new java.io.IOException("No release APK");
                final String download=url;
                runOnUiThread(() -> new android.app.AlertDialog.Builder(this).setTitle("Update "+tag).setMessage("Download the signed APK from your repository?").setNegativeButton("Cancel",null).setPositiveButton("Download",(d,w)->{
                    android.app.DownloadManager.Request request=new android.app.DownloadManager.Request(Uri.parse(download));
                    request.setTitle("EmuCap "+tag);
                    request.setMimeType("application/vnd.android.package-archive");
                    request.setNotificationVisibility(android.app.DownloadManager.Request.VISIBILITY_VISIBLE_NOTIFY_COMPLETED);
                    request.setDestinationInExternalPublicDir(android.os.Environment.DIRECTORY_DOWNLOADS,"EmuCap-"+tag+".apk");
                    ((android.app.DownloadManager)getSystemService(DOWNLOAD_SERVICE)).enqueue(request);
                    Toast.makeText(this,"Open the completed download to install",Toast.LENGTH_LONG).show();
                }).show());
            } catch(Exception e){runOnUiThread(() -> Toast.makeText(this,"Update check failed: "+e.getMessage(),Toast.LENGTH_LONG).show());}
        }).start();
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
        action(root,"Check for updates", () -> checkUpdates());
        action(root,"Project repository", () -> startActivity(new Intent(Intent.ACTION_VIEW,Uri.parse("https://github.com/kasetheace/emucap"))));
        setContentView(scroll);
    }
}
