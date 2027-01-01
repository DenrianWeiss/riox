package org.cirnobox.riox

import android.app.*
import android.content.*
import android.content.pm.PackageManager
import android.hardware.display.*
import android.hardware.input.InputManager
import android.os.*
import android.view.*
import rikka.shizuku.Shizuku
import java.util.concurrent.ConcurrentHashMap

// This class runs only in the local Shizuku UserService or the explicit root service.
// No network access, remote commands, package installation or arbitrary intents.
class DisplayAgent : IDisplay.Stub() {
    private val ctx by lazy {
        val type = Class.forName("android.app.ActivityThread")
        val at = type.getMethod("currentActivityThread").invoke(null)
        val sys = type.getMethod("getSystemContext").invoke(at) as Context
        if (Process.myUid() == 2000) sys.createPackageContext("com.android.shell",0) else sys
    }
    private val displays = ConcurrentHashMap<Int,VirtualDisplay>()
    @Volatile private var dark = false
    @Volatile private var owner:IBinder?=null
    override fun watch(client:IBinder)=local {
        if(owner!=client){
            client.linkToDeath({ if(owner==client)shutdown() },0)
            owner=client
        }
    }
    private val appUid by lazy { ctx.packageManager.getPackageUid(BuildConfig.APPLICATION_ID,0) }
    private fun checkCaller() {
        require(Binder.getCallingUid() == appUid || Binder.getCallingUid() == Process.myUid())
    }
    private fun <T> local(block:()->T):T {
        checkCaller()
        val identity = Binder.clearCallingIdentity()
        try { return block() } finally { Binder.restoreCallingIdentity(identity) }
    }
    override fun create(surface:Surface,w:Int,h:Int,dpi:Int,desktop:Boolean)=local {
        require(w in 256..4096 && h in 256..4096 && dpi in 120..640)
        val dm=ctx.getSystemService(DisplayManager::class.java)
        // Public own-content-only output. No AUTO_MIRROR, SECURE or insecure-keyguard flag.
        val flags=DisplayManager.VIRTUAL_DISPLAY_FLAG_PUBLIC or DisplayManager.VIRTUAL_DISPLAY_FLAG_OWN_CONTENT_ONLY or DisplayManager.VIRTUAL_DISPLAY_FLAG_PRESENTATION
        val trusted = 1 shl 10
        val decorations = if(desktop) 1 shl 9 else 0
        fun make(f:Int)=dm.createVirtualDisplay("Riox",w,h,dpi,surface,f)
        val display=try{make(flags or trusted or decorations)}catch(e:SecurityException){make(flags)}
        checkNotNull(display){"无法创建虚拟显示器"}
        val id=display.display.displayId
        check(id>0)
        displays[id]=display
        id
    }
    override fun resize(id:Int,surface:Surface,w:Int,h:Int,dpi:Int)=local {
        require(w in 256..4096 && h in 256..4096 && dpi in 120..640)
        val v=displays[id]?:return@local false
        v.resize(w,h,dpi); v.surface=surface;true
    }
    private fun moveExisting(task:Int,display:Int):Boolean {
        val service=Class.forName("android.app.ActivityTaskManager").getMethod("getService").invoke(null)
        val options=ActivityOptions.makeBasic().setLaunchDisplayId(display).toBundle()
        val result=Class.forName("android.app.IActivityTaskManager")
            .getMethod("startActivityFromRecents",Int::class.javaPrimitiveType,Bundle::class.java)
            .invoke(service,task,options) as Int
        return result>=0
    }
    override fun launch(id:Int,component:String)=local {
        require(displays.containsKey(id))
        val c=requireNotNull(ComponentName.unflattenFromString(component))
        val info=ctx.packageManager.getActivityInfo(c,0)
        require(info.exported && c.packageName!=BuildConfig.APPLICATION_ID)
        val home=Intent(Intent.ACTION_MAIN).addCategory(Intent.CATEGORY_HOME).setPackage(c.packageName)
        val isHome=ctx.packageManager.queryIntentActivities(home,0).any{it.activityInfo.name==c.className}
        val normal=Intent(Intent.ACTION_MAIN).addCategory(Intent.CATEGORY_LAUNCHER).setPackage(c.packageName)
        require(isHome || ctx.packageManager.queryIntentActivities(normal,0).any{it.activityInfo.name==c.className})
        // If this is already a standalone task, preserve its current activity.
        if(!isHome){
            val moved=runCatching{
                val am=ctx.getSystemService(ActivityManager::class.java)
                val task=am.getRunningTasks(256).firstOrNull{
                    it.baseActivity==c && it.topActivity?.packageName==c.packageName &&
                        it.javaClass.getField("displayId").getInt(it) in setOf(0,id)
                } ?:return@runCatching false
                if(task.javaClass.getField("displayId").getInt(task)==id)return@runCatching true
                val before=tasksOn(0).firstOrNull()
                if(!moveExisting(task.id,id))return@runCatching false
                if(before!=null && before.id!=task.id)runCatching{
                    val current=tasksOn(0)
                    if(current.firstOrNull()?.baseIntent?.hasCategory(Intent.CATEGORY_HOME)==true &&
                        current.any{it.id==before.id})moveExisting(before.id,0)
                }
                top(id).startsWith(c.packageName+"/")
            }.getOrDefault(false)
            if(moved)return@local
        }
        val category=if(isHome) Intent.CATEGORY_HOME else Intent.CATEGORY_LAUNCHER
        val process=ProcessBuilder("/system/bin/am","start","--display",id.toString(),
            "-a", Intent.ACTION_MAIN,"-c",category,"-n",c.flattenToString())
            .redirectErrorStream(true).start()
        val result=process.inputStream.bufferedReader().use{it.readText()}
        check(process.waitFor()==0 && !result.contains("Error") && !result.contains("Exception")){
            "系统拒绝在独立屏幕上启动该应用"
        }
    }
    override fun top(id:Int)=local {
        require(displays.containsKey(id))
        val tasks=ctx.getSystemService(ActivityManager::class.java).getRunningTasks(256)
        val task=tasks.firstOrNull{it.javaClass.getField("displayId").getInt(it)==id}
        task?.topActivity?.flattenToString().orEmpty()
    }
    override fun input(id:Int,event:InputEvent)=local {
        if(!displays.containsKey(id))return@local false
        InputEvent::class.java.getMethod("setDisplayId",Int::class.javaPrimitiveType).invoke(event,id)
        val m=ctx.getSystemService(InputManager::class.java)
        InputManager::class.java.getMethod("injectInputEvent",InputEvent::class.java,Int::class.javaPrimitiveType).invoke(m,event,0) as Boolean
    }
    // Use the logical built-in display only. Never suspend or lock the device.
    private fun powerBuiltIn(on:Boolean):Boolean {
        if(Build.VERSION.SDK_INT<35)return false
        return runCatching{
            val global=Class.forName("android.hardware.display.DisplayManagerGlobal")
            val dm=global.getMethod("getInstance").invoke(null)
            global.getMethod("requestDisplayPower",Int::class.javaPrimitiveType,
                Boolean::class.javaPrimitiveType).invoke(dm,Display.DEFAULT_DISPLAY,on) as Boolean
        }.getOrDefault(false)
    }
    @Synchronized override fun panel(on:Boolean)=local {
        if(on&&!dark)return@local true
        if(!on&&displays.isEmpty())return@local false
        if(powerBuiltIn(on)){
            dark=!on
            return@local true
        }
        runCatching {
            val sc=Class.forName("android.view.SurfaceControl")
            val control=if(sc.methods.any{it.name=="getPhysicalDisplayIds"})sc
                else Class.forName("com.android.server.display.DisplayControl")
            val ids=control.getMethod("getPhysicalDisplayIds").invoke(null) as LongArray
            val token=control.getMethod("getPhysicalDisplayToken",Long::class.javaPrimitiveType).invoke(null,ids.first())
            sc.getMethod("setDisplayPowerMode",IBinder::class.java,Int::class.javaPrimitiveType).invoke(null,token,if(on)2 else 0)
            dark=!on
        }.isSuccess
    }
    private fun tasksOn(id:Int)=runCatching{
        ctx.getSystemService(ActivityManager::class.java).getRunningTasks(256).filter{
            it.javaClass.getField("displayId").getInt(it)==id
        }
    }.getOrDefault(emptyList())

    @Synchronized override fun release(id:Int)=local {
        val v=displays.remove(id)?:return@local
        val previous=tasksOn(0).firstOrNull()
        val moved=tasksOn(id).map{it.id}.toSet()
        v.release()
        // Android sometimes promotes a task from a released display. Only
        // restore focus if that specific task displaced the local foreground.
        if(previous!=null && moved.isNotEmpty())runCatching{
            Thread.sleep(100)
            val current=tasksOn(0)
            if(current.firstOrNull()?.id in moved && current.any{it.id==previous.id} &&
                !ctx.getSystemService(KeyguardManager::class.java).isKeyguardLocked){
                moveExisting(previous.id,0)
            }
        }
        if(displays.isEmpty()&&dark)panel(true)
    }
    override fun destroy(){checkCaller();shutdown()}
    private fun shutdown(){
        displays.values.forEach{it.release()};displays.clear()
        if(dark)runCatching{panel(true)}
        kotlin.system.exitProcess(0)
    }
    companion object {
        // app_process entry used by the optional root launcher. ADB runs it as shell only for testing.
        @JvmStatic fun main(args:Array<String>){
            Looper.prepareMainLooper()
            Class.forName("android.app.ActivityThread").getMethod("systemMain").invoke(null)
            val agent=DisplayAgent()
            val packet=Bundle().apply{putBinder("agent",agent)}
            val intent=Intent().setComponent(ComponentName(BuildConfig.APPLICATION_ID,Attach::class.java.name))
                .addFlags(Intent.FLAG_RECEIVER_FOREGROUND).putExtras(packet)
            agent.ctx.sendBroadcast(intent)
            Handler(Looper.getMainLooper()).postDelayed({if(agent.owner==null)agent.shutdown()},15000)
            Looper.loop()
        }
    }
}
class Attach:BroadcastReceiver(){
    override fun onReceive(context:Context,intent:Intent){
        val binder=intent.extras?.getBinder("agent")?:return
        if(!Access.awaitingRoot.get())return
        Bridge.init(context)
        Access.attach(binder,true)
    }
}
object Access {
    private val client=Binder()
    val awaitingRoot=java.util.concurrent.atomic.AtomicBoolean()
    private var mode=""
    fun restore(context:Context){
        if(Bridge.flag("root"))root(context)
        else if(Bridge.flag("shizuku")){
            Shizuku.addBinderReceivedListenerSticky {
                if(Bridge.flag("shizuku")&&agent==null&&!awaitingRoot.get())bind(context,false)
            }
        }
    }
    fun disconnect(){
        Bridge.prefs.edit().putBoolean("root",false).putBoolean("boot",false).putBoolean("shizuku",false).apply()
        val old=agent
        agent=null
        mode=""
        runCatching{old?.destroy()}
        Bridge.message("已断开独立显示服务")
    }
    @Volatile var agent:IDisplay?=null
    private val connection=object:ServiceConnection{
        override fun onServiceConnected(n:ComponentName,b:IBinder){attach(b)}
        override fun onServiceDisconnected(n:ComponentName){agent=null}
    }
    fun attach(b:IBinder,root:Boolean=false){
        val next=IDisplay.Stub.asInterface(b)
        if(runCatching{next.watch(client)}.isFailure){Bridge.message("无法连接显示服务");return}
        mode=if(root)"Root" else "Shizuku"
        Bridge.prefs.edit().putBoolean("root",root).putBoolean("shizuku",!root).apply()
        agent=next
        b.linkToDeath({if(agent?.asBinder()==b){agent=null;Bridge.message("显示服务已断开，请重新连接")}},0)
        Bridge.message("$mode 显示服务已连接")
    }
    fun bind(a:Context,request:Boolean=true){
        if(agent!=null||awaitingRoot.get()){
            Bridge.message("请先断开当前显示服务")
            return
        }
        runCatching {
            require(Shizuku.pingBinder()){"请先启动 Shizuku"}
            if(Shizuku.checkSelfPermission()!=PackageManager.PERMISSION_GRANTED){
                if(request)Shizuku.requestPermission(41)
                else Bridge.message("请在设置中重新授权 Shizuku")
            }else{
                val args=Shizuku.UserServiceArgs(ComponentName(a,DisplayAgent::class.java))
                    .daemon(false).processNameSuffix("display").version(BuildConfig.VERSION_CODE)
                Shizuku.bindUserService(args,connection)
            }
        }.onFailure{Bridge.message(it.message?:"请先安装并启动 Shizuku")}
    }
    fun root(context:Context){
        if(agent!=null||!awaitingRoot.compareAndSet(false,true)){
            Bridge.message("请先断开当前显示服务")
            return
        }
        Bridge.message("正在连接 Root 服务")
        kotlin.concurrent.thread {
            runCatching{
                val path=context.applicationInfo.sourceDir
                require(path.matches(Regex("[a-zA-Z0-9/_.=+~-]+")))
                val result=ProcessBuilder("su","-c","CLASSPATH=$path app_process /system/bin org.cirnobox.riox.DisplayAgent").start().waitFor()
                if(result!=0&&agent==null){
                    Bridge.prefs.edit().putBoolean("root",false).apply()
                    Bridge.message("未获得 Root 权限。使用 Magisk 时，请在「超级用户」中添加 Riox，再重试。")
                }
            }.onFailure{
                Bridge.prefs.edit().putBoolean("root",false).apply()
                Bridge.message("无法调用 su，请确认已安装 Root 管理器，或改用 Shizuku")
            }
            awaitingRoot.set(false)
        }
    }
}
