package org.cirnobox.riox

import android.app.*
import android.content.*
import android.content.pm.PackageManager
import android.graphics.Typeface
import android.media.projection.MediaProjectionManager
import android.os.*
import android.provider.Settings
import android.view.*
import android.widget.*
import rikka.shizuku.Shizuku

class MainActivity:Activity(){
    private val b=Bridge
    private lateinit var body:LinearLayout
    private lateinit var status:TextView
    private var page=0
    private var selected=""
    private var peers=mapOf<String,String>()
    private var pairing=false
    private var previous=""
    private var target:String?=null
    private val permission=Shizuku.OnRequestPermissionResultListener{code,result->
        if(code==41){
            if(result==PackageManager.PERMISSION_GRANTED)Access.bind(this)
            else b.message("Shizuku 未授权，仍可使用普通投屏")
        }
    }
    private fun dp(v:Int)=(resources.displayMetrics.density*v).toInt()
    private fun LinearLayout.text(s:String,size:Int=16):TextView=TextView(context).also{
        it.text=s;it.textSize=size.toFloat();it.setPadding(dp(8),dp(12),dp(8),dp(8))
        if(size>=20)it.setTypeface(null,Typeface.BOLD)
        addView(it)
    }
    private fun LinearLayout.btn(label:String,action:()->Unit)=Button(context).also{
        it.isAllCaps=false;it.text=label;it.setOnClickListener{action()};addView(it)
    }
    private fun LinearLayout.toggle(key:String,label:String,default:Boolean=false,after:(Boolean)->Unit={}){
        addView(Switch(context).apply{
            text=label;textSize=16f;setPadding(dp(8),dp(14),dp(8),dp(14))
            isChecked=b.flag(key,default)
            setOnCheckedChangeListener{_,on->b.prefs.edit().putBoolean(key,on).apply();b.io.execute{b.configure()};after(on)}
        })
    }
    private fun runTask(task:()->String,done:(String)->Unit){
        b.io.execute{val result=runCatching(task).getOrDefault("操作失败");runOnUiThread{if(!isDestroyed)done(result)}}
    }
    override fun onCreate(state:Bundle?){
        super.onCreate(state)
        requestWindowFeature(Window.FEATURE_NO_TITLE)
        b.init(this)
        startForegroundService(Intent(this,Host::class.java))
        Shizuku.addRequestPermissionResultListener(permission)
        val root=LinearLayout(this).apply{orientation=LinearLayout.VERTICAL;setPadding(dp(14),dp(10),dp(14),dp(10))}
        root.setOnApplyWindowInsetsListener{v,i->val bars=i.getInsets(WindowInsets.Type.systemBars());v.setPadding(dp(14)+bars.left,bars.top+dp(8),dp(14)+bars.right,bars.bottom+dp(8));i}
        val header=LinearLayout(this).apply{gravity=Gravity.CENTER_VERTICAL}
        header.text("Riox",26).layoutParams=LinearLayout.LayoutParams(0,-2,1f)
        header.btn("通知历史"){history()}
        root.addView(header)
        status=root.text(b.status,14)
        body=LinearLayout(this).apply{orientation=LinearLayout.VERTICAL}
        root.addView(ScrollView(this).apply{addView(body)},LinearLayout.LayoutParams(-1,0,1f))
        val nav=LinearLayout(this)
        listOf("设备","应用","设置").forEachIndexed{i,s->nav.btn(s){cancelPair();page=i;draw()}.layoutParams=LinearLayout.LayoutParams(0,-2,1f)}
        root.setOnDragListener{_,event->
            when(event.action){
                DragEvent.ACTION_DRAG_STARTED -> true
                DragEvent.ACTION_DROP -> {
                    val permission=requestDragAndDropPermissions(event)
                    val files=ArrayList<android.net.Uri>()
                    val clip=event.clipData
                    for(i in 0 until clip.itemCount)clip.getItemAt(i).uri?.let{files.add(it)}
                    val drop=Intent(Intent.ACTION_SEND_MULTIPLE).putParcelableArrayListExtra(Intent.EXTRA_STREAM,files)
                    if(files.isEmpty())drop.putExtra(Intent.EXTRA_TEXT,clip.getItemAt(0).text)
                    offer(drop){permission?.release()}
                    true
                }
                else -> false
            }
        }
        root.addView(nav);setContentView(root)
        if(!b.flag("setup"))page=2
        draw();handleIntent(intent)

        b.main.post(object:Runnable{
            override fun run(){
                if(isDestroyed)return
                if(pairing)pair("poll")
                else if(page==0)refresh()
                b.main.postDelayed(this,if(pairing)700 else 4000)
            }
        })
    }
    override fun onNewIntent(intent:Intent){super.onNewIntent(intent);handleIntent(intent)}
    private fun offer(i:Intent,finish:()->Unit={}){
        runTask({b.rpc("devices")}){data->
            val targets=data.lines().map{it.split('\t')}.filter{it.size==3&&it[0] in b.grants&&it[1]=="1"}
            if(!b.flag("clip")||targets.isEmpty()){
                finish()
                b.message(if(!b.flag("clip"))"请在设置中开启剪贴板与文件同步" else "没有已授权的在线电脑")
                return@runTask
            }
            AlertDialog.Builder(this).setTitle("发送到哪台电脑？")
                .setItems(targets.map{it[2]}.toTypedArray()){_,index->Transfers.share(i,targets[index][0],finish)}
                .setNegativeButton("取消"){_,_->finish()}.setOnCancelListener{finish()}.show()
        }
    }
    private fun handleIntent(i:Intent){
        if(i.action==Intent.ACTION_SEND||i.action==Intent.ACTION_SEND_MULTIPLE){
            offer(i)
        }
        if(i.getBooleanExtra("history",false))history()
    }
    override fun onResume(){super.onResume();Transfers.foreground=this;b.callback={status.text=b.status;if(page==2&&!pairing)draw()};status.text=b.status}
    override fun onPause(){b.callback=null;Transfers.foreground=null;super.onPause()}
    override fun onDestroy(){Shizuku.removeRequestPermissionResultListener(permission);cancelPair();super.onDestroy()}
    private fun refresh()=runTask({b.rpc("devices")}){s->
        if(page!=0||pairing)return@runTask
        peers=s.lines().mapNotNull{val a=it.split('\t');if(a.size==3)a[0] to (a[2]+if(a[1]=="1")"  在线" else "  离线")else null}.toMap()
        if(selected !in peers)selected=peers.keys.firstOrNull().orEmpty()
        draw()
    }
    private fun cancelPair(){if(pairing){pairing=false;b.io.execute{b.rpc("cancel")}}}
    private fun pair(op:String,arg:String=""){
        pairing=true
        runTask({b.rpc(op,arg)}){s->
            if(!pairing||(op=="poll"&&s==previous))return@runTask
            previous=s
            val a=s.split("\n")
            if(a.size<6){pairing=false;b.message("配对服务不可用");draw();return@runTask}
            body.removeAllViews();body.text(a[4],22)
            when(a[0]){
                "0"->{
                    body.text("请同时在电脑打开添加设备。"+a[5],14)
                    a.drop(6).filter{it.isNotEmpty()}.forEachIndexed{i,v->body.btn(v){pair("choose",i.toString())}}
                    body.btn("输入电脑 IP"){
                        val field=EditText(this)
                        AlertDialog.Builder(this).setTitle("连接地址").setView(field).setPositiveButton("连接"){_,_->pair("ip",field.text.toString())}.show()
                    }
                }
                "3"->{body.text(a[3]+"\n请在两端核对数字。共享后，对方可运行并控制允许的应用。")
                    body.btn("确认并允许共享"){pair("choose","0")}
                    body.btn("仅配对"){pair("choose","3")}}
                "4"->{
                    pairing=false;selected=a[1]
                    if(a[6]=="3")saveGrants(b.grants+selected)
                    b.message("配对完成");page=0;refresh();return@runTask
                }
                "5"->body.text(a.drop(6).joinToString("\n"))
                else ->body.text("等待另一台设备确认")
            }
            body.btn("取消"){cancelPair();draw()}
        }
    }
    private fun saveGrants(ids:Set<String>){b.prefs.edit().putStringSet("grants",ids).apply();b.io.execute{b.configure()}}
    private fun projection(peer:String?){
        target=peer
        startActivityForResult(getSystemService(MediaProjectionManager::class.java).createScreenCaptureIntent(),22)
    }
    override fun onRequestPermissionsResult(code:Int,permissions:Array<out String>,results:IntArray){
        super.onRequestPermissionsResult(code,permissions,results)
        if(code==31||code==33){
            if(results.firstOrNull()!=PackageManager.PERMISSION_GRANTED){
                b.prefs.edit().putBoolean("sound",false).apply()
                b.io.execute{b.configure()}
                b.message("没有录音权限，已关闭声音传输")
            }else if(code==33)projection(null)
        }
    }
    override fun onActivityResult(code:Int,result:Int,data:Intent?){
        super.onActivityResult(code,result,data)
        if(code==22&&result==RESULT_OK&&data!=null)
            startForegroundService(Intent(this,Host::class.java).putExtra("data",data).putExtra("peer",target))
    }
    private fun draw(){
        body.removeAllViews()
        with(body){
            when(page){
                0->{
                    text(Build.MODEL,22)
                    toggle("share","允许应用共享",true)
                    btn("添加设备"){previous="";pair("pair")}
                    for((id,name) in peers)btn((if(id==selected)"✓  " else "")+name){selected=id;draw()}
                    if(selected.isNotBlank()){
                        val ok=selected in b.grants
                        btn(if(ok)"停止向此设备共享" else "允许此设备启动和控制应用"){saveGrants(if(ok)b.grants-selected else b.grants+selected);b.main.postDelayed({draw()},300)}
                        if(ok)btn("普通投屏（仅查看）"){projection(selected)}
                    }
                    text("正在运行",20)
                    Windows.list().forEach{(id,label)->btn("停止共享   $label"){Windows.stop(id);draw()}}
                    btn("关闭手机屏幕"){runCatching{check(Access.agent?.panel(false)==true)}.onFailure{b.message("本机不支持关闭物理屏幕")}}
                    btn("恢复手机屏幕"){runCatching{Access.agent?.panel(true)}}
                }
                1->{
                    text("发送到电脑",22);text(peers[selected]?:"请先在设备页选择电脑")
                    btn("刷新应用"){runTask({b.refresh();""}){draw()}}
                    b.catalog.entries.sortedBy{it.value.label}.forEach{(pkg,a)->
                        if(a.home){btn((if(pkg==b.prefs.getString("launcher",""))"✓ " else "")+"虚拟桌面  "+a.label){b.prefs.edit().putString("launcher",pkg).apply();draw()}}
                        else btn((if(b.allowed(pkg))"" else "已排除  ")+a.label){
                            AlertDialog.Builder(this@MainActivity).setTitle(a.label).setItems(arrayOf("在所选电脑打开",if(b.allowed(pkg))"不共享此应用" else "允许共享")){_,which->
                                if(which==0){
                                    if(selected !in b.grants)b.message("请先选择已授权的电脑")
                                    else b.io.execute{runCatching{Windows.open(selected,pkg)}.onFailure{b.message(it.message?:"无法启动应用")}}
                                }else{
                                    val deny=b.prefs.getStringSet("deny",emptySet()).orEmpty()
                                    b.prefs.edit().putStringSet("deny",if(pkg in deny)deny-pkg else deny+pkg).apply();draw()
                                }
                            }.show()
                        }
                    }
                }
                else->{
                    text(if(b.flag("setup"))"共享设置" else "欢迎使用 Riox",22)
                    text("普通投屏由系统选窗。独立运行应用需要 Shizuku 或 Root。仅向可信设备开放共享。")
                    btn("连接 Shizuku"){Access.bind(this@MainActivity)}
                    btn("使用 Root 授权"){Access.root(this@MainActivity)}
                    if(Access.agent==null){
                        val manager=packageManager.getLaunchIntentForPackage("com.topjohnwu.magisk")
                        if(manager!=null)btn("打开 Magisk"){
                            startActivity(manager)
                        }
                    }
                    if(Access.agent!=null)btn("断开独立显示服务"){
                        Access.disconnect()
                        draw()
                    }
                    if(b.flag("root"))toggle("boot","通过 Magisk 模块在解锁后启动 Root 服务")
                    toggle("dark","连接后立即关闭物理屏幕")
                    toggle("clip","同步剪贴板与文件")
                    toggle("sound","发送允许捕获的应用声音"){if(it)requestPermissions(arrayOf(android.Manifest.permission.RECORD_AUDIO),31)}
                    if(b.flag("sound"))text("只传输允许捕获的应用声音，手机仍可能同时播放。",14)
                    btn("授权音频捕获"){
                        if(checkSelfPermission(android.Manifest.permission.RECORD_AUDIO)==PackageManager.PERMISSION_GRANTED)projection(null)
                        else requestPermissions(arrayOf(android.Manifest.permission.RECORD_AUDIO),33)
                    }
                    text("通知",20)
                    toggle("receive","接收其他设备通知",true){if(it&&Build.VERSION.SDK_INT>=33)requestPermissions(arrayOf(android.Manifest.permission.POST_NOTIFICATIONS),32)}
                    toggle("send","发送本机通知（含私人内容）"){if(it)startActivity(Intent(Settings.ACTION_NOTIFICATION_LISTENER_SETTINGS))}
                    toggle("linkNotices","允许已授权电脑点击通知打开对应应用",true)
                    toggle("clear","同步清除通知",true)
                    btn("历史保留 ${b.prefs.getInt("days",7)} 天"){
                        AlertDialog.Builder(this@MainActivity).setItems(arrayOf("不保存","1 天","7 天","30 天")){_,i->
                            b.prefs.edit().putInt("days",intArrayOf(0,1,7,30)[i]).apply();b.io.execute{b.configure()};draw()
                        }.show()
                    }
                    btn("完成设置"){
                        b.prefs.edit().putBoolean("setup",true).apply()
                        if(b.flag("receive",true)&&Build.VERSION.SDK_INT>=33)requestPermissions(arrayOf(android.Manifest.permission.POST_NOTIFICATIONS),32)
                        page=0;refresh()
                    }
                    btn("退出 Riox"){
                        Windows.list().forEach{Windows.stop(it.first)}
                        stopService(Intent(this@MainActivity,Host::class.java));finishAndRemoveTask();Process.killProcess(Process.myPid())
                    }
                }
            }
        }
    }
    private fun history(){
        val q=EditText(this).apply{hint="搜索通知"}
        val box=LinearLayout(this).apply{orientation=LinearLayout.VERTICAL;addView(q)}
        val rows=LinearLayout(this).apply{orientation=LinearLayout.VERTICAL}
        box.addView(ScrollView(this).apply{addView(rows)})
        fun load(){runTask({b.rpc("history",q.text.toString())}){text->
            rows.removeAllViews()
            text.lines().forEach{line->val parts=line.split('\t',limit=2);if(parts.size==2)rows.btn(parts[1]){
                AlertDialog.Builder(this).setMessage("删除本机这条记录？").setPositiveButton("删除"){_,_->b.io.execute{b.rpc("erase",parts[0])};load()}.setNegativeButton("取消",null).show()
            }}
        }}
        q.setOnEditorActionListener{_,_,_->load();true};load()
        AlertDialog.Builder(this).setTitle("通知历史").setView(box).setPositiveButton("完成",null).setNegativeButton("清空历史"){_,_->
            AlertDialog.Builder(this).setMessage("清空本机全部通知历史？").setPositiveButton("清空"){_,_->b.io.execute{b.rpc("erase","*")}}.setNegativeButton("取消",null).show()
        }.show()
    }
}
