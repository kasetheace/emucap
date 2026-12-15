package com.sky.SkyEmu;


import static android.view.InputDevice.SOURCE_GAMEPAD;
import static android.view.InputDevice.SOURCE_JOYSTICK;
import static android.view.KeyEvent.*;

import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.database.Cursor;
import android.graphics.Rect;
import android.graphics.Color;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.provider.OpenableColumns;
import android.provider.DocumentsContract;
import android.content.ContentResolver;
import java.text.SimpleDateFormat;
import java.util.Date;
import android.text.InputType;
import android.util.DisplayMetrics;
import android.util.Log;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewTreeObserver;
import android.view.Window;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputMethodManager;

import android.app.NativeActivity;
import android.app.AlertDialog;
import android.hardware.input.InputManager;
import android.os.Handler;
import android.os.Looper;
import android.view.Gravity;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.Toast;
import androidx.core.content.FileProvider;
import android.widget.EditText;
import android.widget.FrameLayout;

import androidx.browser.customtabs.CustomTabsIntent;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.io.FileInputStream;
import java.util.zip.GZIPOutputStream;
import java.security.Key;
import java.util.Locale;
import java.util.Vector;

public class EnhancedNativeActivity extends NativeActivity {
    final static int APP_STORAGE_ACCESS_REQUEST_CODE = 501; // Any value
    final static int STORAGE_PERMISSION_CODE = 501; // Any value
    final static int FILE_PICKER_REQUEST_CODE = 123;
    final static String TAG="SkyEmu"; // Any value
    public Rect visibleRect;
    public EditText invisibleEditText;
    public View mRootView;
    private Vector<Integer> keyboardEvents;
    private boolean first_event;
    CustomTabsIntent authIntent;
    private Button emucapRecordButton;
    private Button emucapShareButton;
    private Button emucapAnalyzeButton;
    private volatile boolean emucapRecording;
    private volatile boolean emucapSaving;
    private volatile boolean emucapHasExport;
    private volatile boolean emucapExportOK=false;
    private String emucapTestLabel="Manual";
    public int emucapTraceStatus(){return (emucapRecording?1:0)|(emucapSaving?2:0)|(emucapHasExport?4:0)|(emucapExportOK?8:0);}
    public void emucapTraceAction(int action){runOnUiThread(()->{
        if(action>=101 && action<=106 && !emucapRecording && !emucapSaving && emucapRecordButton!=null){
            String[] labels={"Idle","Movement","Jump","Combo","Energy","Special"};
            emucapTestLabel=labels[action-101];emucapRecordButton.performClick();
        }
        else if(action==0 && emucapRecordButton!=null && emucapRecordButton.isEnabled())emucapRecordButton.performClick();
        else if(action==1 && emucapAnalyzeButton!=null)emucapAnalyzeButton.performClick();
        else if(action==2 && emucapHasExport && emucapShareButton!=null)emucapShareButton.performClick();
        else if(action==3)emucapChooseFolder();
        else if(action==4)emucapControllerOptions();
    });}
    private volatile int emucapPadStatus;
    private String emucapPadName = "No controller";
    private boolean emucapAutoHide = true;
    private boolean emucapShortcuts = true;
    private boolean emucapL3, emucapR3, emucapChord;
    private InputManager emucapInputManager;
    private final InputManager.InputDeviceListener emucapDevices = new InputManager.InputDeviceListener(){
        public void onInputDeviceAdded(int id){emucapRefreshPads();}
        public void onInputDeviceRemoved(int id){emucapRefreshPads();}
        public void onInputDeviceChanged(int id){emucapRefreshPads();}
    };
    private void emucapRefreshPads(){
        String name=null;
        for(int id:InputDevice.getDeviceIds()){
            InputDevice d=InputDevice.getDevice(id);
            if(d!=null && !d.isVirtual() && ((d.getSources()&SOURCE_GAMEPAD)==SOURCE_GAMEPAD || (d.getSources()&SOURCE_JOYSTICK)==SOURCE_JOYSTICK)){name=d.getName();break;}
        }
        emucapPadName=name==null?"No controller":name;
        emucapPadStatus=(name==null?0:1)|(emucapAutoHide?2:0);
        if(name==null){emucapL3=false;emucapR3=false;emucapChord=false;}
    }
    public int emucapControllerStatus(){return emucapPadStatus;}
    private boolean emucapShortcut(KeyEvent e){
        if(!emucapShortcuts || (e.getSource()&SOURCE_GAMEPAD)!=SOURCE_GAMEPAD)return false;
        int key=e.getKeyCode();
        if(key!=KEYCODE_BUTTON_THUMBL && key!=KEYCODE_BUTTON_THUMBR)return false;
        boolean down=e.getAction()==ACTION_DOWN;
        if(key==KEYCODE_BUTTON_THUMBL)emucapL3=down;else emucapR3=down;
        if(emucapL3 && emucapR3 && !emucapChord){emucapChord=true;if(emucapRecordButton!=null && emucapRecordButton.isEnabled())emucapRecordButton.performClick();}
        if(!emucapL3 && !emucapR3)emucapChord=false;
        return true;
    }
    private void emucapControllerOptions(){
        new AlertDialog.Builder(this).setTitle("Controller: "+emucapPadName)
            .setMultiChoiceItems(new String[]{"Hide touchscreen when connected","L3 + R3 toggles recording"},new boolean[]{emucapAutoHide,emucapShortcuts},(d,which,checked)->{
                if(which==0)emucapAutoHide=checked;else {emucapShortcuts=checked;emucapL3=false;emucapR3=false;emucapChord=false;}
                getPreferences(MODE_PRIVATE).edit().putBoolean("autoHidePad",emucapAutoHide).putBoolean("padShortcuts",emucapShortcuts).apply();emucapRefreshPads();
            }).setPositiveButton("Done",null).show();
    }
    @Override protected void onDestroy(){if(emucapInputManager!=null)emucapInputManager.unregisterInputDeviceListener(emucapDevices);super.onDestroy();}
    private File emucapLastTrace;
    private File emucapLastExport;
    private Uri emucapLastPublic;
    private static final int EMUCAP_FOLDER_REQUEST=812;
    private static final String EXPORT_TREE="traceExportTree";
    private File emucapTraceDir(){
        File root=getExternalFilesDir(null);
        return new File(root==null?getFilesDir():root,"emucap-traces");
    }
    private void emucapChooseFolder(){
        Intent i=new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE);
        i.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION|Intent.FLAG_GRANT_WRITE_URI_PERMISSION|Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION);
        startActivityForResult(i,EMUCAP_FOLDER_REQUEST);
    }
    private Uri emucapPublish(File file) throws IOException {
        String chosen=getPreferences(MODE_PRIVATE).getString(EXPORT_TREE,null);
        if(chosen==null)return null;
        Uri tree=Uri.parse(chosen);
        Uri dir=DocumentsContract.buildDocumentUriUsingTree(tree,DocumentsContract.getTreeDocumentId(tree));
        ContentResolver resolver=getContentResolver();
        Uri dest=DocumentsContract.createDocument(resolver,dir,"application/gzip",file.getName());
        if(dest==null)throw new IOException("Cannot create export");
        try(InputStream in=new FileInputStream(file);OutputStream out=resolver.openOutputStream(dest,"w")){
            if(out==null)throw new IOException("Cannot open export");
            byte[] buf=new byte[65536];int n;
            while((n=in.read(buf))!=-1)out.write(buf,0,n);
        }catch(Exception e){try{DocumentsContract.deleteDocument(resolver,dest);}catch(Exception ignored){}throw new IOException(e);}
        return dest;
    }
    private File emucapCompress(File source) throws IOException {
        File dest=new File(source.getParentFile(),source.getName()+".gz");
        File temp=new File(dest.getPath()+".part");
        try(InputStream in=new FileInputStream(source);GZIPOutputStream out=new GZIPOutputStream(new FileOutputStream(temp))){
            byte[] buf=new byte[65536];int n;
            while((n=in.read(buf))!=-1)out.write(buf,0,n);
        }catch(IOException e){temp.delete();throw e;}
        if(!temp.renameTo(dest)){temp.delete();throw new IOException("Cannot finalize gzip");}
        return dest;
    }
    private void emucapRestoreLatest(){
        File[] files=emucapTraceDir().listFiles((dir,name)->name.endsWith(".json.gz"));
        if(files==null)return;
        for(File f:files)if(emucapLastExport==null||f.lastModified()>emucapLastExport.lastModified())emucapLastExport=f;
        if(emucapLastExport!=null){
            File raw=new File(emucapLastExport.getPath().substring(0,emucapLastExport.getPath().length()-3));
            if(raw.isFile())emucapLastTrace=raw;
            emucapShareButton.setVisibility(View.VISIBLE);
            emucapHasExport=true;
        }
    }


    static {
        System.loadLibrary("SkyEmu");
    }
    public void requestPermissions() {
    }
    public float getDPIScale(){
        DisplayMetrics metrics = getResources().getDisplayMetrics();
        getWindowManager().getDefaultDisplay().getRealMetrics(metrics);
        return metrics.density * 1.20f;
    }
    public static String getLanguage() {
        return Locale.getDefault().toString();
    }
    /*Handle permission request results*/
    @Override
    public void onRequestPermissionsResult(int requestCode, String[] permissions, int[] grantResults) {
        super.onRequestPermissionsResult(requestCode, permissions, grantResults);
        if (requestCode == STORAGE_PERMISSION_CODE){
            if (grantResults.length > 0){
                //check each permission if granted or not
                boolean write = grantResults[0] == PackageManager.PERMISSION_GRANTED;
                boolean read = grantResults[1] == PackageManager.PERMISSION_GRANTED;

                if (write && read){
                    //External Storage permissions granted
                    Log.d(TAG, "onRequestPermissionsResult: External Storage permissions granted");
                }
                else{
                    //External Storage permission denied
                    Log.d(TAG, "onRequestPermissionsResult: External Storage permission denied");
                }
            }
        }
    }

    public float getVisibleBottom(){
        return visibleRect.bottom;
    }
    public float getVisibleTop(){
        return visibleRect.top;
    }
    public int getEvent(){
        if(first_event){
            Intent intent = getIntent();
            Uri data = intent.getData();
            if (intent.getAction()==Intent.ACTION_VIEW&&data != null) {
                loadURI(data,true);
            }
            first_event=false;
        }
        if(keyboardEvents.isEmpty())return -1;
        int val = keyboardEvents.get(0);
        keyboardEvents.remove(0);
        return val;
    }
    public void showKeyboard(){
        Window win =this.getWindow();
        NativeActivity activity = this;
        runOnUiThread(new Runnable() {
            @Override
            public void run() {
                if(invisibleEditText==null){
                    FrameLayout.LayoutParams mRparams = new FrameLayout.LayoutParams(FrameLayout.LayoutParams.WRAP_CONTENT, FrameLayout.LayoutParams.WRAP_CONTENT);
                    invisibleEditText = new EditText(activity);
                    invisibleEditText.setLayoutParams(mRparams);
                    invisibleEditText.setRawInputType(InputType.TYPE_CLASS_TEXT);
                    invisibleEditText.setImeOptions(EditorInfo.IME_FLAG_NO_EXTRACT_UI);
                    // Set an OnKeyListener to intercept key events
                    invisibleEditText.setOnKeyListener(new View.OnKeyListener() {
                        @Override
                        public boolean onKey(View v, int keyCode, KeyEvent event) {
                            // Consume the key event to prevent it from reaching the EditText
                            // So, that we don not duplicate the inputs relayed through the C code for onKey.
                            return true;
                        }
                    });
                    ((FrameLayout)mRootView).addView(invisibleEditText);
                }
                invisibleEditText.requestFocus();
                InputMethodManager imm = (InputMethodManager) getSystemService(Context.INPUT_METHOD_SERVICE);
                imm.showSoftInput(invisibleEditText, InputMethodManager.SHOW_IMPLICIT);
            }
        });
    }

    public void hideKeyboard()
    {
        Window win =this.getWindow();
        runOnUiThread(new Runnable() {
            @Override
            public void run() {
                ((FrameLayout)mRootView).removeView(invisibleEditText);
                invisibleEditText = null;
            }
        });
    }
    public void pollKeyboard(){
        runOnUiThread(new Runnable() {
            @Override
            public void run() {
                if(invisibleEditText==null)return;
                int pre = 0;
                boolean inserted = false;
                if(invisibleEditText.getSelectionEnd()!= invisibleEditText.getText().length()-8){
                    int distance =  invisibleEditText.getText().length()-invisibleEditText.getSelectionEnd()-8;
                    for(int c=0; c<distance;++c ){
                        //Left Arrow
                        keyboardEvents.add(1| 0x40000000);
                    }
                    distance =  invisibleEditText.getSelectionEnd()-(invisibleEditText.getText().length()-8);
                    for(int c=0; c<distance;++c ){
                        //Right Arrow
                        keyboardEvents.add(2| 0x40000000);
                    }
                }
                for (int c : invisibleEditText.getText().toString().chars().toArray()) {
                    if (pre < 8) {
                        if (c == '\1') {
                            pre++;
                            continue;
                        } else {
                            while (pre < 8) {
                                inserted=true;
                                // Backspace
                                keyboardEvents.add(11 | 0x40000000);
                                pre++;
                            }
                        }
                    }
                    if(pre>=invisibleEditText.getText().length()-8){
                        break;
                    }
                    pre++;
                    inserted=true;
                    //Enter
                    if(c=='\n'){keyboardEvents.add(13 |0x40000000);
                    }else keyboardEvents.add(c);
                }
                while (pre < 8) {
                    inserted=true;
                    keyboardEvents.add(11 | 0x40000000);
                    pre++;
                }
                if(inserted) {
                    invisibleEditText.setText("\1\1\1\1\1\1\1\1\2\2\2\2\2\2\2\2");
                    invisibleEditText.setSelection(invisibleEditText.getText().length()-8);
                }
                if(invisibleEditText.getSelectionEnd()!= invisibleEditText.getText().length()-8)
                    invisibleEditText.setSelection(invisibleEditText.getText().length()-8);
            }
        });
    }
    private File copyFileToExternalDirectory(Uri sourceFilePath, String destinationDirectoryPath, String filename) {
        File sourceFile = new File(sourceFilePath.getPath());
        if(sourceFile!=null)Log.i("FilePicker","Source File Exists\n");
        File destinationDirectory = new File(destinationDirectoryPath);
        if(destinationDirectory!=null)Log.i("FilePicker","Destination File Exists\n");

        if (!destinationDirectory.exists()) {
            destinationDirectory.mkdirs();
        }

        File copiedFile = new File(destinationDirectory, filename);
        if(copiedFile!=null)Log.i("FilePicker","Copied File Exists\n");

        try (InputStream in = getContentResolver().openInputStream(sourceFilePath);
             OutputStream out = new FileOutputStream(copiedFile)) {
            byte[] buffer = new byte[1024];
            int length;
            while ((length = in.read(buffer)) > 0) {
                out.write(buffer, 0, length);
            }
            Log.i("FilePicker","Done copying\n");
            return copiedFile;
        } catch (IOException e) {
            e.printStackTrace();
            return null;
        }
    }
    protected void onCreate(Bundle savedInstanceState) {
        first_event=true;
        super.onCreate(savedInstanceState);
        Window mRootWindow = getWindow();
        mRootView = mRootWindow.getDecorView().findViewById(android.R.id.content);
        invisibleEditText=null;
        keyboardEvents = new Vector<Integer>(5);

        EnhancedNativeActivity activity = this;
        mRootView.getViewTreeObserver().addOnGlobalLayoutListener(
            new ViewTreeObserver.OnGlobalLayoutListener() {
                public void onGlobalLayout(){
                    Rect r = new Rect();
                    View view = mRootWindow.getDecorView();
                    view.getWindowVisibleDisplayFrame(r);
                    activity.visibleRect = r;
                }
            });

        int currentApiVersion = Build.VERSION.SDK_INT;

        final int flags = View.SYSTEM_UI_FLAG_LAYOUT_STABLE
                | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION
                | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN
                | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
                | View.SYSTEM_UI_FLAG_FULLSCREEN
                | View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY;
        mRootWindow.getDecorView().setOnGenericMotionListener(new View.OnGenericMotionListener() {
            @Override
            public boolean onGenericMotion(View view, MotionEvent event) {
                for(int i=0;i<event.getPointerCount();++i){
                    for (InputDevice.MotionRange range: event.getDevice().getMotionRanges()) {
                        int ax = range.getAxis();
                        float v = event.getAxisValue(ax,i);
                        int int_val = (int)(v*32767.);
                        int skyemu_event = 0x10000000|(ax<<16)|(int_val&0xffff);
                        keyboardEvents.add(skyemu_event);
                    }
                }
                // If the event is not the back button press, let it propagate as usual
                return false;
            }
        });
        // This work only for android 4.4+
        if(currentApiVersion >= Build.VERSION_CODES.KITKAT){
            getWindow().getDecorView().setSystemUiVisibility(flags);

            // Code below is to handle presses of Volume up or Volume down.
            // Without this, after pressing volume buttons, the navigation bar will
            // show up and won't hide
            final View decorView = getWindow().getDecorView();
            decorView
                    .setOnSystemUiVisibilityChangeListener(new View.OnSystemUiVisibilityChangeListener()
                    {
                        @Override
                        public void onSystemUiVisibilityChange(int visibility)
                        {
                            if((visibility & View.SYSTEM_UI_FLAG_FULLSCREEN) == 0)
                            {
                                decorView.setSystemUiVisibility(flags);
                            }
                        }
                    });
        }
        emucapAutoHide=getPreferences(MODE_PRIVATE).getBoolean("autoHidePad",true);
        emucapShortcuts=getPreferences(MODE_PRIVATE).getBoolean("padShortcuts",true);
        emucapInputManager=(InputManager)getSystemService(INPUT_SERVICE);
        if(emucapInputManager!=null)emucapInputManager.registerInputDeviceListener(emucapDevices,new Handler(Looper.getMainLooper()));
        emucapRefreshPads();
        emucapAddOverlay();
    }
    /* Optional in-game tracing overlay. It does not affect normal SkyEmu input. */
    private native boolean emucapStartTrace(String spoolDirectory);
    private native boolean emucapStopTrace(String absolutePath);

    private int emucapDp(float value) {
        return Math.round(value * getResources().getDisplayMetrics().density);
    }

    private void emucapAddOverlay() {
        FrameLayout root = (FrameLayout) mRootView;
        LinearLayout controls = new LinearLayout(this);
        controls.setOrientation(LinearLayout.HORIZONTAL);
        controls.setBackgroundColor(Color.argb(185, 15, 18, 25));
        controls.setPadding(emucapDp(3), 0, emucapDp(3), 0);

        emucapRecordButton = new Button(this);
        emucapRecordButton.setText("● Trace");
        emucapRecordButton.setAllCaps(false);
        emucapRecordButton.setTextSize(16);
        emucapRecordButton.setMinHeight(emucapDp(48));
        emucapRecordButton.setFocusable(false);
        controls.addView(emucapRecordButton);

        emucapShareButton = new Button(this);
        emucapShareButton.setText("Share");
        emucapShareButton.setTextSize(16);
        emucapShareButton.setMinHeight(emucapDp(48));
        emucapShareButton.setAllCaps(false);
        emucapShareButton.setFocusable(false);
        emucapShareButton.setVisibility(View.GONE);
        controls.addView(emucapShareButton);
        emucapAnalyzeButton = new Button(this);
        emucapAnalyzeButton.setText("Analyze");
        emucapAnalyzeButton.setTextSize(16);
        emucapAnalyzeButton.setMinHeight(emucapDp(48));
        emucapAnalyzeButton.setAllCaps(false);
        emucapAnalyzeButton.setFocusable(false);
        controls.addView(emucapAnalyzeButton);
        Button pad=new Button(this);
        pad.setText("Pad");pad.setAllCaps(false);pad.setTextSize(16);pad.setMinHeight(emucapDp(48));pad.setFocusable(false);
        pad.setOnClickListener(v->emucapControllerOptions());controls.addView(pad);

        FrameLayout.LayoutParams position = new FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.WRAP_CONTENT, FrameLayout.LayoutParams.WRAP_CONTENT,
                Gravity.BOTTOM | Gravity.CENTER_HORIZONTAL);
        position.bottomMargin = emucapDp(8);
        position.rightMargin = 0;
        // Native emulator toolbar now owns presentation; retain buttons as UI-thread action handlers.

        emucapRecordButton.setOnClickListener(v -> {
            if (!emucapRecording) {
                emucapExportOK=false;
                if (emucapStartTrace(getFilesDir().getAbsolutePath())) {
                    emucapRecording = true;
                    emucapRecordButton.setText("■ Save trace");
                    emucapShareButton.setVisibility(View.GONE);
                    Toast.makeText(this, "Recording GBA activity: play the move, then save",
                            Toast.LENGTH_SHORT).show();
                } else {
                    Toast.makeText(this, "Could not start trace", Toast.LENGTH_SHORT).show();
                }
                return;
            }

            File traceDir=emucapTraceDir();
            if(!traceDir.isDirectory()&&!traceDir.mkdirs()){
                Toast.makeText(this,"Could not create trace folder",Toast.LENGTH_LONG).show();return;
            }
            String stamp=new SimpleDateFormat("yyyy-MM-dd_HH-mm-ss-SSS",Locale.US).format(new Date());
            final File output=new File(traceDir,"EmuCap-GBA-"+emucapTestLabel+"-"+stamp+".json");
            emucapSaving=true;
            emucapRecordButton.setEnabled(false);
            emucapRecordButton.setText("Saving...");
            new Thread(()->{
                boolean success=emucapStopTrace(output.getAbsolutePath());
                File packed=null;Uri published=null;String warning=null;
                if(success){
                    try{packed=emucapCompress(output);}catch(IOException e){warning="Compression failed; raw trace retained.";}
                    if(packed!=null)try{published=emucapPublish(packed);}catch(Exception e){warning="Folder unavailable; private export retained.";}
                }
                final File ready=packed;final Uri publicUri=published;final String notice=warning;
                runOnUiThread(()->{
                    emucapExportOK=success && ready!=null;emucapTestLabel="Manual";
                    emucapRecording=false;emucapSaving=false;emucapRecordButton.setEnabled(true);emucapRecordButton.setText("● Trace");
                    if(success){
                        emucapLastTrace=output;emucapLastExport=ready;emucapLastPublic=publicUri;emucapHasExport=true;
                        emucapShareButton.setVisibility(View.VISIBLE);
                        Toast.makeText(this,notice!=null?notice:publicUri!=null?"Saved in your EmuCap folder":"Saved privately. Choose export folder to save in Documents/EmuCap.",Toast.LENGTH_LONG).show();
                    }else Toast.makeText(this,"Could not save trace",Toast.LENGTH_LONG).show();
                });
            },"EmuCap-Export").start();
        });

        emucapAnalyzeButton.setOnClickListener(v -> {
            Intent analysis = new Intent(this, TraceViewerActivity.class);
            if (emucapLastTrace != null && emucapLastTrace.isFile())
                analysis.putExtra("trace_path", emucapLastTrace.getAbsolutePath());
            startActivity(analysis);
        });

        emucapShareButton.setOnClickListener(v->{
            File file=emucapLastExport!=null?emucapLastExport:emucapLastTrace;
            if(file==null||!file.isFile())return;
            Uri uri=FileProvider.getUriForFile(this,getPackageName()+".provider",file);
            Intent share=new Intent(Intent.ACTION_SEND);
            share.setType(file.getName().endsWith(".gz")?"application/gzip":"application/json");
            share.putExtra(Intent.EXTRA_STREAM,uri);
            share.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
            startActivity(Intent.createChooser(share,"Share EmuCap trace"));
        });
        pad.setOnLongClickListener(v->{emucapChooseFolder();return true;});
        emucapAnalyzeButton.setOnLongClickListener(v->{emucapChooseFolder();return true;});
        emucapRestoreLatest();
        if(getPreferences(MODE_PRIVATE).getString(EXPORT_TREE,null)==null){
            new AlertDialog.Builder(this).setTitle("Choose EmuCap export folder")
              .setMessage("In the file picker open Documents, create an EmuCap folder, then tap Use this folder. Every saved trace will automatically export there. You can also hold Analyze or Pad to change the folder.")
              .setPositiveButton("Choose folder",(d,w)->emucapChooseFolder()).setNegativeButton("Later",null).show();
        }
    }

    public void openFile(){
        Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        intent.setType("*/*");
        intent.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION
                | Intent.FLAG_GRANT_WRITE_URI_PERMISSION
                | Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION
                | Intent.FLAG_GRANT_PREFIX_URI_PERMISSION);
        startActivityForResult(intent, FILE_PICKER_REQUEST_CODE);
    }
    public String getFileName(Uri uri) {
        String result = null;
        if (uri.getScheme().equals("content")) {
            Cursor cursor = getContentResolver().query(uri, null, null, null, null);
            try {
                if (cursor != null && cursor.moveToFirst()) {
                    result = cursor.getString(cursor.getColumnIndex(OpenableColumns.DISPLAY_NAME));
                }
            } finally {
                cursor.close();
            }
        }
        if (result == null) {
            result = uri.getPath();
            int cut = result.lastIndexOf('/');
            if (cut != -1) {
                result = result.substring(cut + 1);
            }
        }
        return result;
    }
    @Override
    public boolean onKeyDown(int keycode, KeyEvent event) {
        if(emucapShortcut(event))return true;
        if (event.getKeyCode() == KeyEvent.KEYCODE_BACK) {
            return true;
        }
        int gamepad_keycode = event.getKeyCode()&0xffff;

        if((event.getSource() & SOURCE_JOYSTICK)!=SOURCE_JOYSTICK){
            int skyemu_event = gamepad_keycode | 0x20000000;
            if(event.getAction()==ACTION_DOWN)skyemu_event|=(1<<16);
            keyboardEvents.add(skyemu_event);
            if((event.getSource() & SOURCE_GAMEPAD)==SOURCE_GAMEPAD)return true;
        }
        // If the event is not the back button press, let it propagate as usual
        return false;
    }
    @Override
    public boolean onKeyUp(int keycode, KeyEvent event) {
        if(emucapShortcut(event))return true;
        if (event.getKeyCode() == KeyEvent.KEYCODE_BACK) {
            return true;
        }
        int gamepad_keycode = event.getKeyCode()&0xffff;

        if((event.getSource() & SOURCE_JOYSTICK)!=SOURCE_JOYSTICK){
            int skyemu_event = gamepad_keycode | 0x20000000;
            if(event.getAction()==ACTION_DOWN)skyemu_event|=(1<<16);
            keyboardEvents.add(skyemu_event);
            if((event.getSource() & SOURCE_GAMEPAD)==SOURCE_GAMEPAD)return true;
        }
        // If the event is not the back button press, let it propagate as usual
        return false;
    }
    public void loadURI(Uri selectedFileUri, boolean is_rom){
        String filename = getFileName(selectedFileUri);
        File file = new File(selectedFileUri.getPath());//create path from uri
        Log.i("SkyEmu", "Selected file path: " + filename);

        if (selectedFileUri != null) {
            // Get the original file's path using its URI
            // Copy the file to the external directory
            String externalDirectoryPath = getExternalFilesDir(null).getAbsolutePath();
            File copiedFile = copyFileToExternalDirectory(selectedFileUri, externalDirectoryPath,filename);

            if (copiedFile != null) {
                String copiedFilePath = copiedFile.getAbsolutePath();
                if(is_rom)se_android_load_rom(copiedFilePath);
                se_android_load_file(copiedFilePath);
                Log.i("SkyEmu", "Copied file path: " + copiedFilePath);
            }
        }
    }
    public void openCustomTab(String url){
        authIntent = new CustomTabsIntent.Builder().build();
        authIntent.intent.addFlags(Intent.FLAG_ACTIVITY_CLEAR_TOP);
        authIntent.launchUrl(EnhancedNativeActivity.this, Uri.parse(url));
    }
    @Override
    public void onActivityResult(int requestCode, int resultCode, Intent data) {
        if(requestCode==EMUCAP_FOLDER_REQUEST){
            if(resultCode==RESULT_OK && data!=null && data.getData()!=null){
                Uri folder=data.getData();
                try{
                    getContentResolver().takePersistableUriPermission(folder,data.getFlags()&(Intent.FLAG_GRANT_READ_URI_PERMISSION|Intent.FLAG_GRANT_WRITE_URI_PERMISSION));
                    getPreferences(MODE_PRIVATE).edit().putString(EXPORT_TREE,folder.toString()).apply();
                    Toast.makeText(this,"EmuCap export folder saved",Toast.LENGTH_SHORT).show();
                    final File latest=emucapLastExport;
                    if(latest!=null)new Thread(()->{try{emucapLastPublic=emucapPublish(latest);}catch(Exception ignored){runOnUiThread(()->Toast.makeText(this,"Could not copy latest export; use Share",Toast.LENGTH_LONG).show());}},"EmuCap-Folder").start();
                }catch(Exception e){Toast.makeText(this,"Could not access folder",Toast.LENGTH_LONG).show();}
            }
            return;
        }

        // If the selection didn't work
        if (resultCode != RESULT_OK) {
            // Exit without doing anything else
            return;
        } else {
            if (requestCode == FILE_PICKER_REQUEST_CODE && data != null) {
                Uri selectedFileUri = data.getData();
                loadURI(selectedFileUri,false);
            }
        }
    }
    public native void se_android_load_file(String filePath);
    public native void se_android_load_rom(String filePath);
}
