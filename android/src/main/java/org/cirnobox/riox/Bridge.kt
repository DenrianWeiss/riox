package org.cirnobox.riox

import android.app.*
import android.content.*
import android.content.pm.ServiceInfo
import android.graphics.*
import android.media.projection.*
import android.net.wifi.WifiManager
import android.os.*
import android.view.KeyEvent
import java.util.concurrent.Executors
import java.util.concurrent.ConcurrentHashMap

object Bridge {
    data class App(val label:String,val component:String,val uid:Int,val home:Boolean)
    lateinit var app:Context
    val prefs get()=app.getSharedPreferences("riox",0)
    @Volatile var grants=setOf<String>()
    @Volatile var catalog=mapOf<String,App>()
    @Volatile var status="准备连接"
    @Volatile var callback:(()->Unit)?=null
    val main=Handler(Looper.getMainLooper())
    val io=Executors.newSingleThreadExecutor()
    private val icons=ConcurrentHashMap<String,ByteArray>()
    private val empty=byteArrayOf()
    @JvmStatic external fun native(op:ByteArray,arg:ByteArray):ByteArray
    fun rpc(op:String,arg:String="")=native(op.toByteArray(),arg.toByteArray()).decodeToString()
    fun message(text:String){status=text;main.post{callback?.invoke()}}
    @Synchronized fun init(context:Context){
        if(::app.isInitialized)return
        app=context.applicationContext
        System.loadLibrary("srvxnode")
        System.loadLibrary("riox_core")
        io.execute {
            val net=app.getSystemService(android.net.ConnectivityManager::class.java)
            val host=net.getLinkProperties(net.activeNetwork)?.linkAddresses?.map{it.address}
                ?.firstOrNull{it is java.net.Inet4Address && !it.isLoopbackAddress}?.hostAddress.orEmpty()
            val result=rpc("start",app.filesDir.absolutePath+"\n"+Build.MODEL+"\n"+host)
            if(result!="OK"){message(result);return@execute}
            refresh()
            configure()
            message("局域网已就绪")
        }
    }
    fun refresh(){
        val pm=app.packageManager
        val items=linkedMapOf<String,App>()
        for(category in listOf(Intent.CATEGORY_LAUNCHER,Intent.CATEGORY_HOME)){
            val home=category==Intent.CATEGORY_HOME
            for(r in pm.queryIntentActivities(Intent(Intent.ACTION_MAIN).addCategory(category),0)){
                val a=r.activityInfo
                if(a.packageName in setOf("com.topjohnwu.magisk","moe.shizuku.privileged.api"))continue
                if(!a.exported||a.packageName==app.packageName||a.packageName=="android")continue
                val label=r.loadLabel(pm).toString().replace(Regex("[\\p{Cntrl}]")," ").take(200)
                val key=if(home)"home:"+a.packageName else a.packageName
                items.putIfAbsent(key,App(label,ComponentName(a.packageName,a.name).flattenToString(),a.applicationInfo.uid,home))
            }
        }
        icons.clear();catalog=items
    }
    fun allowed(pkg:String)=catalog.containsKey(pkg)&&pkg.removePrefix("home:") !in prefs.getStringSet("deny",emptySet()).orEmpty()
    fun icon(key:String,side:Int=128):ByteArray?{
        val info=catalog[key]?:return null
        return runCatching{
            icons.getOrPut("$side/$key"){
                val d=app.packageManager.getActivityIcon(ComponentName.unflattenFromString(info.component)!!)
                val b=Bitmap.createBitmap(side,side,Bitmap.Config.ARGB_8888)
                d.setBounds(0,0,side,side);d.draw(Canvas(b))
                val pixels=IntArray(side*side)
                b.getPixels(pixels,0,side,0,0,side,side)
                ByteArray(side*side*4){i->
                    val value=pixels[i/4];val alpha=value ushr 24
                    (if(i%4==3)alpha else (value ushr ((i%4)*8) and 255)*alpha/255).toByte()
                }
            }
        }.getOrNull()
    }
    fun flag(key:String,default:Boolean=false)=prefs.getBoolean(key,default)
    fun configure(){
        grants=if(flag("share",true))prefs.getStringSet("grants",emptySet()).orEmpty().toSet() else emptySet()
        rpc("grants",grants.joinToString("\n"))
        val settings=listOf(flag("sound"),flag("clip"),flag("send"),flag("receive",true),flag("clear",true))
        rpc("prefs",settings.joinToString(""){if(it)"1" else "0"}+prefs.getInt("days",7))
        Windows.reap()
        Alerts.refresh()
    }
    fun commit(id:Int,value:String){
        val agent=Access.agent?:return
        if(!flag("clip")){message("此字符需要开启剪贴板同步");return}
        Transfers.setText(value)
        val k=KeyEvent.KEYCODE_PASTE
        for(a in 0..1)agent.input(id,KeyEvent(a,k))
    }
    @JvmStatic fun handle(operation:ByteArray,data:ByteArray):ByteArray{
        val command=operation.decodeToString()
        val key=command.substringAfter(':',"")
        val op=command.substringBefore(':')
        return try {
            when(op){
                "apps"->catalog.filter{allowed(it.key)&&(!it.value.home||it.key==prefs.getString("launcher",""))}
                    .map{it.key+"\t"+(if(it.value.home)"虚拟桌面  " else "")+it.value.label}.joinToString("\n").toByteArray()
                "icon"->if(allowed(data.decodeToString()))icon(data.decodeToString())?:empty else empty
                "open"->{
                    check(key in grants)
                    val pkg=data.decodeToString()
                    require(!pkg.startsWith("home:") || pkg==prefs.getString("launcher",""))
                    Windows.open(key,pkg,pkg.startsWith("home:")).toByteArray()
                }
                "frame"->if(key in grants)Windows.frame(key,data) else empty
                "lost"->{Windows.lost(key);empty}
                "audio","pcm","silence","clipRead","clipWrite","confirm"->Transfers.handle(op,key,data)
                else->Alerts.handle(op,key,data)
            }
        }catch(t:Throwable){
            if(BuildConfig.DEBUG)android.util.Log.w("Riox","$op: "+t.javaClass.simpleName)
            if(op=="open"||op=="frame")message(t.message?:"无法打开应用，请检查显示服务")
            if(op=="open" && t is IllegalStateException && t.message?.startsWith("视频编码资源")==true)
                "RESOURCE".toByteArray() else empty
        }
    }
}
class Host:Service(){
    private val reap=object:Runnable{
        override fun run(){Windows.reap();Bridge.main.postDelayed(this,5000)}
    }
    private var multicast:WifiManager.MulticastLock?=null
    override fun onBind(i:Intent?)=null
    private var started=false
    private fun begin(){
        Bridge.init(this)
        started=true
        multicast=getSystemService(WifiManager::class.java)?.createMulticastLock("Riox")?.apply{acquire()}
        Bridge.main.post(reap)
    }
    override fun onStartCommand(intent:Intent?,flags:Int,startId:Int):Int{
        val prefs=getSharedPreferences("riox",0)
        val skipBoot=intent?.getBooleanExtra("magisk_boot",false)==true &&
            (!prefs.getBoolean("boot",false)||!prefs.getBoolean("root",false))
        val first=!started
        val nm=getSystemService(NotificationManager::class.java)
        nm.createNotificationChannel(NotificationChannel("host","连接状态",NotificationManager.IMPORTANCE_LOW))
        val data=intent?.getParcelableExtra<Intent>("data")
        val notification=Notification.Builder(this,"host").setSmallIcon(R.drawable.riox)
            .setContentTitle(if(first&&skipBoot)"Riox 正在检查启动设置" else "Riox 正在运行")
            .setContentText("点按查看共享设备和应用")
            .setContentIntent(PendingIntent.getActivity(this,0,Intent(this,MainActivity::class.java),PendingIntent.FLAG_IMMUTABLE))
            .setOngoing(true).build()
        var types=ServiceInfo.FOREGROUND_SERVICE_TYPE_CONNECTED_DEVICE
        if(data!=null||Transfers.projection!=null)types=types or ServiceInfo.FOREGROUND_SERVICE_TYPE_MEDIA_PROJECTION
        startForeground(1,notification,types)
        // Even a declined foreground-service start must acknowledge Android
        // before stopping. Never initialize networking or su in that case.
        if(skipBoot){
            if(first){
                stopForeground(STOP_FOREGROUND_REMOVE)
                stopSelf(startId)
            }
            return START_NOT_STICKY
        }
        if(first){
            begin()
            Access.restore(applicationContext)
        }
        if(data!=null){
            Transfers.projection?.stop()
            val p=getSystemService(MediaProjectionManager::class.java).getMediaProjection(Activity.RESULT_OK,data)?:return START_NOT_STICKY
            Transfers.projection=p
            p.registerCallback(object:MediaProjection.Callback(){
                override fun onStop(){
                    if(Transfers.projection==p){
                        Transfers.projection=null
                        Transfers.endAudio()
                        Bridge.message("系统已停止投屏和声音捕获")
                    }
                }
            },Bridge.main)
            intent.getStringExtra("peer")?.let{peer->if(peer in Bridge.grants)runCatching{Windows.mirror(peer,p)}.onFailure{Bridge.message("系统投屏启动失败")}}
        }
        return START_NOT_STICKY
    }
    override fun onDestroy(){Bridge.main.removeCallbacks(reap);multicast?.release();Transfers.projection?.stop();super.onDestroy()}
}
