package org.audioplaybackconnector.receiver;

import android.Manifest;
import android.app.Activity;
import android.app.Dialog;
import android.bluetooth.*;
import android.content.*;
import android.content.pm.PackageManager;
import android.content.res.ColorStateList;
import android.graphics.*;
import android.graphics.drawable.*;
import android.net.Uri;
import android.os.*;
import android.provider.Settings;
import android.view.*;
import android.widget.*;
import java.util.*;

public final class ReceiverActivity extends Activity {
    private static final int BG=0xfff6f8fc, WHITE=0xffffffff, INK=0xff111b30, MUTED=0xff546780,
        LINE=0xffdce5f2, BLUE=0xff295fee, TINT=0xffeaf1ff, MINT=0xff68e6c0, DARK=0xff101b31;
    private static final int MATCH=-1, WRAP=-2;
    private final List<BluetoothDevice> paired = new ArrayList<>();
    private String selected="";
    private boolean bluetoothRestricted;
    private int screen=-1;
    private LinearLayout page;
    private TextView badge, format, note, computer;
    private final TextView[] values=new TextView[4], details=new TextView[4];
    private Wave wave;
    private Chronometer clock;
    private Dialog sheet;
    private final BroadcastReceiver changes = new BroadcastReceiver() {
        @Override public void onReceive(Context c, Intent i) { render(false); }
    };
    private String t(String cn,String en) {
        return "zh".equals(getResources().getConfiguration().getLocales().get(0).getLanguage()) ? cn : en;
    }
    private int dp(int n) { return Math.round(n*getResources().getDisplayMetrics().density); }
    private GradientDrawable shape(int color,int radius,int stroke) {
        GradientDrawable g=new GradientDrawable(); g.setColor(color); g.setCornerRadius(dp(radius));
        if(stroke!=0) g.setStroke(dp(1),stroke); return g;
    }
    private LinearLayout box(boolean row,int pad) {
        LinearLayout b=new LinearLayout(this); b.setOrientation(row?0:1);
        b.setPadding(dp(pad),dp(pad),dp(pad),dp(pad)); if(row)b.setGravity(Gravity.CENTER_VERTICAL);
        return b;
    }
    private TextView text(String s,int size,int color,boolean bold) {
        TextView v=new TextView(this); v.setText(s); v.setTextSize(size); v.setTextColor(color);
        v.setTypeface(Typeface.create(bold?"sans-serif-medium":"sans-serif",Typeface.NORMAL)); return v;
    }
    private void gap(LinearLayout parent,int size) {
        View spacer=new View(this);
        parent.addView(spacer,parent.getOrientation()==0?dp(size):1,parent.getOrientation()==0?1:dp(size));
    }
    private void grow(LinearLayout row,View child) {row.addView(child,new LinearLayout.LayoutParams(0,WRAP,1));}
    private void action(View v,String description,Runnable run) {
        v.setContentDescription(description); v.setFocusable(true); v.setOnClickListener(w->run.run());
        v.setForeground(new RippleDrawable(ColorStateList.valueOf(0x203665bb),null,shape(WHITE,18,0)));
    }
    private TextView button(String title,int fg,int bg,Runnable click) {
        TextView v=text(title,15,fg,true); v.setMinHeight(dp(48));v.setGravity(Gravity.CENTER);
        v.setPadding(dp(12),0,dp(12),0);v.setBackground(shape(bg,14,0));action(v,title,click);return v;
    }

    @Override public void onCreate(Bundle saved) {
        super.onCreate(saved);
        getWindow().setStatusBarColor(BG); getWindow().setNavigationBarColor(BG);
        getWindow().getDecorView().setSystemUiVisibility(View.SYSTEM_UI_FLAG_LIGHT_STATUS_BAR|View.SYSTEM_UI_FLAG_LIGHT_NAVIGATION_BAR);
        ScrollView scroll=new ScrollView(this);scroll.setFillViewport(true);scroll.setBackgroundColor(BG);
        if(Build.VERSION.SDK_INT>=35) scroll.setOnApplyWindowInsetsListener((v,insets)->{
            android.graphics.Insets b=insets.getInsets(WindowInsets.Type.systemBars()|WindowInsets.Type.displayCutout());
            v.setPadding(b.left,b.top,b.right,b.bottom);return insets;
        });
        page=box(false,20);scroll.addView(page);setContentView(scroll);
        selected=getPreferences(MODE_PRIVATE).getString("computer","");
    }
    private boolean allowed() {return Build.VERSION.SDK_INT<31 || checkSelfPermission(Manifest.permission.BLUETOOTH_CONNECT)==PackageManager.PERMISSION_GRANTED;}
    @Override protected void onStart() {
        super.onStart();IntentFilter f=new IntentFilter(PlaybackService.UPDATE);
        if(Build.VERSION.SDK_INT>=33)registerReceiver(changes,f,Context.RECEIVER_NOT_EXPORTED);else registerReceiver(changes,f);
    }
    @Override protected void onResume(){super.onResume();loadDevices();}
    @Override protected void onStop(){unregisterReceiver(changes);super.onStop();}
    @Override protected void onDestroy(){if(sheet!=null)sheet.dismiss();super.onDestroy();}
    @Override public void onRequestPermissionsResult(int r,String[] p,int[] result){super.onRequestPermissionsResult(r,p,result);loadDevices();}
    private void loadDevices(){
        paired.clear();BluetoothAdapter adapter=getSystemService(BluetoothManager.class).getAdapter();
        bluetoothRestricted=false;
        try {
            if(allowed() && adapter!=null && adapter.isEnabled()) paired.addAll(adapter.getBondedDevices());
        } catch(SecurityException denied) {
            // A grant can change, or its Bluetooth app-op can still be restricted.
            bluetoothRestricted=true;
        }
        paired.sort((a,b)->name(a).compareToIgnoreCase(name(b)));
        if(!PlaybackService.active && device()==null)selected=paired.isEmpty()?"":paired.get(0).getAddress();
        render(true);
    }
    private String name(BluetoothDevice d){
        try {
            String n=d.getName();if(n!=null&&!n.isEmpty())return n;
        } catch(SecurityException denied){ /* The address still identifies a known peer. */ }
        return d.getAddress();
    }
    private BluetoothDevice device(){for(BluetoothDevice d:paired)if(d.getAddress().equals(selected))return d;return null;}
    private String peer(){BluetoothDevice d=device();return d==null?(selected.isEmpty()?t("选择电脑","Select PC"):selected):name(d);}
    private void listen(){
        if(PlaybackService.active){stopService(new Intent(this,PlaybackService.class));return;}
        if(!allowed()){requestPermissions(new String[]{Manifest.permission.BLUETOOTH_CONNECT},1);return;}
        if(device()==null){chooseDevice();return;}
        startForegroundService(new Intent(this,PlaybackService.class).putExtra("computer",selected));
        SharedPreferences prefs=getPreferences(MODE_PRIVATE);prefs.edit().putString("computer",selected).apply();
        if(!prefs.getBoolean("backgroundHintShown",false)){prefs.edit().putBoolean("backgroundHintShown",true).apply();background(true);}
    }
    private void render(boolean force){
        PlaybackService.AudioState a=PlaybackService.audio;
        int next=!PlaybackService.active?0:a==null?1:2;
        if(force||screen!=next){
            screen=next;page.removeAllViews();wave=null;
            LinearLayout head=box(true,0); grow(head,text("BlueDuplex",27,INK,true));
            badge=text(next==2?t("●  接收中","●  Receiving"):next==1?t("●  等待连接","●  Listening"):t("蓝牙待机","Standby"),12,next==2?0xff08684f:BLUE,true);
            badge.setPadding(dp(12),dp(6),dp(12),dp(6));badge.setBackground(shape(next==2?0xffd9f8ec:TINT,22,0));head.addView(badge);
            page.addView(head);gap(page,22);
            if(next==2)livePage();else standby();
            gap(page,14);page.addView(button(t("后台运行设置","Background settings"),MUTED,0xffeaf0f7,()->background(false)),MATCH,WRAP);
        }
        if(next!=2){
            String status=PlaybackService.status;
            note.setText(next==1?t("等待电脑连接。在电脑托盘左键打开「连接安卓」，选择本机。","Listening. Open Connect Android in the PC tray and select this phone."):
                !allowed()?t("点「开始接收」授权附近设备。","Tap Listen to allow nearby devices."):
                bluetoothRestricted?t("蓝牙读取受限。请从设备选择页打开应用信息，检查附近设备权限。","Bluetooth access is restricted. Check Nearby devices in App info from the device picker."):
                paired.isEmpty()?t("先开启蓝牙并在系统设置中配对电脑。","Enable Bluetooth and pair your computer in Settings."):
                !status.isEmpty()?status:t("开始接收后，在电脑上选择本机即可播放。","Tap Listen, then select this phone on your PC."));
            return;
        }
        String source=PlaybackService.sourceName;
        computer.setText(source.isEmpty()?t("来自电脑","PC audio"):t("来自 ","From ")+source);format.setText(a.format);badge.setContentDescription(a.protocol);
        if(clock.getBase()!=a.since){clock.setBase(a.since);clock.start();}
        protocol.setText("●   LIVE  ·  "+a.protocol);
        values[0].setText(a.buffer+" ms");details[0].setText(a.stats==null?"AudioTrack":t("预存 ","Prefill ")+a.prefill+" ms");
        LiveBuffer.Stats s=a.stats;
        values[1].setText(s==null?"—":s.audio+" /s");details[1].setText(s==null?"":t("链路 ","Wire ")+s.wire+"/100");
        values[2].setText(s==null?"—":s.gap+" ms");details[2].setText(s==null?"":t("解码间隔 ","Decode gap ")+s.decodeGap+" ms");
        values[3].setText(s==null?"—":a.underruns+" / "+s.dropped);details[3].setText(t("累计次数","Cumulative"));
        note.setText(a.reason.isEmpty()?t("前台接收服务运行中","Foreground receiver is running"):a.reason);
    }
    private void standby(){
        LinearLayout map=box(true,16);map.setBackground(shape(WHITE,20,LINE));page.addView(map,MATCH,WRAP);
        endpoint(map,"pc",peer());
        LinearLayout transport=box(false,0);transport.setGravity(Gravity.CENTER);
        Glyph bluetooth=new Glyph("bluetooth",BLUE);bluetooth.setBackground(shape(TINT,32,LINE));
        transport.addView(bluetooth,dp(34),dp(34));gap(transport,5);
        TextView transportName=text("RFCOMM",11,MUTED,false);transportName.setGravity(Gravity.CENTER);
        transport.addView(transportName);map.addView(transport,dp(76),WRAP);
        endpoint(map,"phone",t("本机接收端","This phone"));gap(page,18);
        page.addView(text(t("已配对电脑","Paired computer"),13,MUTED,true));gap(page,7);
        LinearLayout row=box(true,16);row.setBackground(shape(WHITE,16,LINE));LinearLayout labels=box(false,0);
        labels.addView(text(peer(),18,INK,true));labels.addView(text(selected.isEmpty()?"Bluetooth RFCOMM":selected,12,MUTED,false));
        grow(row,labels);if(screen==0){row.addView(text("⌄",24,BLUE,false));action(row,t("选择已配对电脑","Choose a paired computer"),this::chooseDevice);}
        page.addView(row,MATCH,WRAP);
        page.addView(new View(this),new LinearLayout.LayoutParams(1,dp(22),1));
        FrameLayout ring=new FrameLayout(this);ring.setBackground(shape(0xffe8efff,120,0xffcfddff));
        LinearLayout.LayoutParams rp=new LinearLayout.LayoutParams(dp(176),dp(176));rp.gravity=Gravity.CENTER_HORIZONTAL;page.addView(ring,rp);
        FrameLayout halo=new FrameLayout(this);halo.setBackground(shape(0xffc9d9fc,100,0xffb6cafa));ring.addView(halo,new FrameLayout.LayoutParams(dp(148),dp(148),Gravity.CENTER));
        LinearLayout core=box(false,0);core.setGravity(Gravity.CENTER);core.setBackground(shape(BLUE,100,0));halo.addView(core,new FrameLayout.LayoutParams(dp(120),dp(120),Gravity.CENTER));
        core.addView(new Glyph("headphones",WHITE),dp(32),dp(32));gap(core,5);
        String title=screen==1?t("停止接收","Stop"):t("开始接收","Listen");TextView callToAction=text(title,18,WHITE,true);callToAction.setGravity(Gravity.CENTER);core.addView(callToAction);action(core,title,this::listen);
        page.addView(new View(this),new LinearLayout.LayoutParams(1,dp(18),1));
        note=text("",14,MUTED,false);note.setPadding(dp(15),dp(13),dp(15),dp(13));note.setBackground(shape(0xffedf2f9,14,LINE));page.addView(note);
    }
    private void endpoint(LinearLayout parent,String kind,String name){
        LinearLayout col=box(false,0);col.setGravity(Gravity.CENTER);Glyph g=new Glyph(kind,kind.equals("pc")?INK:BLUE);
        g.setBackground(shape(TINT,13,0));col.addView(g,dp(52),dp(52));gap(col,7);
        TextView label=text(name,12,INK,true);label.setGravity(Gravity.CENTER);label.setSingleLine(true);label.setEllipsize(android.text.TextUtils.TruncateAt.END);col.addView(label);
        grow(parent,col);
    }
    private TextView protocol;
    private void livePage(){
        LinearLayout hero=box(false,18);GradientDrawable bg=new GradientDrawable(GradientDrawable.Orientation.TL_BR,new int[]{0xff172d48,DARK});bg.setCornerRadius(dp(22));hero.setBackground(bg);page.addView(hero);
        LinearLayout top=box(true,0);protocol=text("",12,MINT,true);grow(top,protocol);
        clock=new Chronometer(this);clock.setTextColor(0xffa2b8d0);clock.setTextSize(13);top.addView(clock);hero.addView(top);
        gap(hero,12);computer=text("",23,WHITE,true);hero.addView(computer);format=text("",13,0xffb0c2d8,false);hero.addView(format);
        wave=new Wave();hero.addView(wave,MATCH,dp(76));gap(page,16);page.addView(text(t("实时音频监测","Stream telemetry"),14,MUTED,true));
        String[] titles={t("播放缓冲","AudioTrack buffer"),t("解码块速率","Decoded blocks"),t("峰值到达间隔","Peak arrival gap"),t("欠载 / 丢块","Underruns / drops")};
        for(int i=0;i<4;i+=2){
            gap(page,8);LinearLayout line=box(true,0);page.addView(line);
            for(int j=i;j<i+2;j++){
                if(j>i)gap(line,8);LinearLayout cell=box(false,12);cell.setBackground(shape(WHITE,16,LINE));grow(line,cell);
                cell.addView(text("●  "+titles[j],12,MUTED,false));gap(cell,6);
                values[j]=text("",22,INK,true);cell.addView(values[j]);details[j]=text("",11,MUTED,false);cell.addView(details[j]);
            }
        }
        gap(page,14);page.addView(button(t("停止接收","Stop receiving"),0xffad2535,0xffffe3e4,this::listen));gap(page,6);
        note=text("",12,MUTED,false);note.setGravity(Gravity.CENTER);page.addView(note);
    }
    private LinearLayout sheetBody(String heading){
        if(sheet!=null)sheet.dismiss();sheet=new Dialog(this);sheet.requestWindowFeature(Window.FEATURE_NO_TITLE);
        ScrollView sc=new ScrollView(this);LinearLayout body=box(false,22);body.setBackground(shape(BG,22,0));
        View handle=new View(this);handle.setBackground(shape(0xffb5c3d6,4,0));LinearLayout.LayoutParams hp=new LinearLayout.LayoutParams(dp(40),dp(4));hp.gravity=Gravity.CENTER_HORIZONTAL;body.addView(handle,hp);
        gap(body,16);body.addView(text(heading,22,INK,true));gap(body,14);sc.addView(body);sheet.setContentView(sc);
        Window window=sheet.getWindow();window.setBackgroundDrawableResource(android.R.color.transparent);window.setGravity(Gravity.BOTTOM);
        window.setLayout(MATCH,WRAP);sheet.show();return body;
    }
    private void chooseDevice(){
        if(!allowed()){requestPermissions(new String[]{Manifest.permission.BLUETOOTH_CONNECT},1);return;}
        loadDevices();LinearLayout body=sheetBody(t("选择已配对电脑","Paired computers"));
        for(BluetoothDevice d:paired){
            String address=d.getAddress();boolean chosen=address.equals(selected);LinearLayout item=box(false,14);
            item.setBackground(shape(chosen?TINT:WHITE,14,chosen?BLUE:LINE));item.addView(text(name(d),17,INK,true));item.addView(text(address,13,MUTED,false));
            action(item,name(d)+" "+address,()->{selected=address;getPreferences(MODE_PRIVATE).edit().putString("computer",address).apply();sheet.dismiss();render(true);});body.addView(item);gap(body,8);
        }
        if(bluetoothRestricted)body.addView(button(t("应用信息","App info"),BLUE,TINT,()->appInfo(Uri.fromParts("package",getPackageName(),null))));
        body.addView(button(t("系统蓝牙设置","Bluetooth settings"),BLUE,TINT,()->open(new Intent(Settings.ACTION_BLUETOOTH_SETTINGS))));
    }
    private boolean open(Intent intent){
        try{startActivity(intent);return true;}catch(ActivityNotFoundException|SecurityException e){return false;}
    }
    private void background(boolean first){
        boolean exempt=getSystemService(PowerManager.class).isIgnoringBatteryOptimizations(getPackageName());
        LinearLayout body=sheetBody(first?t("锁定最近任务","Protect background playback"):t("后台运行设置","Background settings"));
        LinearLayout lock=box(false,15);lock.setBackground(shape(WHITE,16,LINE));
        lock.addView(text(t("最近任务锁","Recent-apps lock"),16,INK,true));gap(lock,6);
        lock.addView(text(t("打开最近任务，长按 BlueDuplex 卡片或打开卡片菜单，然后点锁形图标。已锁定或没有此选项时可跳过。","Open Recents, hold the BlueDuplex card or open its menu, then tap the padlock. Skip if already locked or unavailable."),14,MUTED,false));body.addView(lock);gap(body,10);
        LinearLayout battery=box(false,15);battery.setBackground(shape(WHITE,16,LINE));body.addView(battery);
        battery.addView(text(t("电池优化","Battery optimization"),16,INK,true));gap(battery,6);
        battery.addView(text(exempt?t("已允许忽略系统电池优化。","Battery exemption enabled."):t("锁屏后经常断开时，可向系统申请豁免。允许后可能增加耗电。","If screen-off audio disconnects, you can request an exemption. This may use more power."),14,MUTED,false));
        Uri app=Uri.fromParts("package",getPackageName(),null);
        if(!exempt){gap(battery,10);battery.addView(button(t("申请豁免","Request exemption"),BLUE,TINT,()->{
            sheet.dismiss();if(!open(new Intent(Settings.ACTION_REQUEST_IGNORE_BATTERY_OPTIMIZATIONS,app))&&!open(new Intent(Settings.ACTION_IGNORE_BATTERY_OPTIMIZATION_SETTINGS)))appInfo(app);
        }));}
        gap(body,12);LinearLayout actions=box(true,0);body.addView(actions);grow(actions,button(t("应用信息","App info"),BLUE,TINT,()->{sheet.dismiss();appInfo(app);}));gap(actions,8);
        grow(actions,button(t("知道了","Done"),WHITE,BLUE,()->sheet.dismiss()));
    }
    private void appInfo(Uri app){if(!open(new Intent(Settings.ACTION_APPLICATION_DETAILS_SETTINGS,app)))Toast.makeText(this,t("请从系统设置打开应用信息","Open App info in system settings"),Toast.LENGTH_LONG).show();}

    private final class Glyph extends View{
        final String kind;final Paint p=new Paint(Paint.ANTI_ALIAS_FLAG);
        Glyph(String k,int c){super(ReceiverActivity.this);kind=k;p.setColor(c);p.setStyle(Paint.Style.STROKE);p.setStrokeWidth(2);p.setStrokeCap(Paint.Cap.ROUND);}
        @Override protected void onDraw(Canvas c){c.save();c.scale(getWidth()/48f,getHeight()/48f);
            if(kind.equals("pc")){c.drawRoundRect(11,13,37,31,2,2,p);c.drawLine(24,31,24,35,p);c.drawLine(18,35,30,35,p);}
            else if(kind.equals("bluetooth")){Path b=new Path();b.moveTo(17,17);b.lineTo(31,30);b.lineTo(23,37);b.lineTo(23,11);b.lineTo(31,18);b.lineTo(17,31);c.drawPath(b,p);}
            else if(kind.equals("phone")){c.drawRoundRect(17,10,31,37,2,2,p);c.drawLine(22,33,26,33,p);}
            else{p.setStrokeWidth(3);c.drawArc(7,6,41,40,180,180,false,p);c.drawRoundRect(7,23,15,37,3,3,p);c.drawRoundRect(33,23,41,37,3,3,p);}
            c.restore();}
    }
    private final class Wave extends View{
        final float[] history=new float[32];final Paint paint=new Paint(Paint.ANTI_ALIAS_FLAG);long last;
        Wave(){super(ReceiverActivity.this);}
        @Override protected void onDraw(Canvas c){
            long now=SystemClock.elapsedRealtime();
            if(now-last>=65){System.arraycopy(history,1,history,0,history.length-1);history[31]=now-PlaybackService.levelTime<180?(float)Math.sqrt(PlaybackService.peak/32768.0):0;last=now;}
            float dx=getWidth()/32f,mid=getHeight()/2f;
            for(int i=0;i<32;i++){float h=dp(2)+history[i]*(mid-dp(4));paint.setColor(Color.rgb(52,172+i*1,235-i*2));c.drawRoundRect(dx*(i+.15f),mid-h,dx*(i+.84f),mid+h,dx/2,dx/2,paint);}
            if(isShown())postInvalidateDelayed(75);
        }
    }
}
