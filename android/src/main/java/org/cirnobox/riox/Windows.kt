package org.cirnobox.riox

import android.app.KeyguardManager
import android.content.*
import android.graphics.*
import android.hardware.display.*
import android.media.*
import android.media.projection.MediaProjection
import android.os.*
import android.view.*
import java.io.*

internal fun payload(write:DataOutputStream.()->Unit):ByteArray{
    val bytes=ByteArrayOutputStream()
    DataOutputStream(bytes).use{it.write()}
    return bytes.toByteArray()
}
internal fun DataOutputStream.field(v:ByteArray){writeInt(v.size);write(v)}
internal fun DataOutputStream.text(v:String)=field(v.toByteArray())

class Encoder(val w:Int,val h:Int) {
    private val codec=MediaCodec.createEncoderByType("video/avc")
    val surface:Surface
    private var config=byteArrayOf()
    private var needKey=true
    init {
        try {
            val format=MediaFormat.createVideoFormat("video/avc",w,h).apply{
                setInteger(MediaFormat.KEY_COLOR_FORMAT,MediaCodecInfo.CodecCapabilities.COLOR_FormatSurface)
                setInteger(MediaFormat.KEY_BIT_RATE,(w*h*4).coerceIn(800000,16000000))
                setInteger(MediaFormat.KEY_FRAME_RATE,60)
                setInteger(MediaFormat.KEY_I_FRAME_INTERVAL,1)
                setInteger(MediaFormat.KEY_MAX_B_FRAMES,0)
                setLong(MediaFormat.KEY_REPEAT_PREVIOUS_FRAME_AFTER,500000)
            }
            codec.configure(format,null,null,MediaCodec.CONFIGURE_FLAG_ENCODE)
            surface=codec.createInputSurface();codec.start()
        }catch(t:Throwable){codec.release();throw t}
    }
    fun reset(){
        needKey=true
        runCatching{codec.setParameters(Bundle().apply{putInt(MediaCodec.PARAMETER_KEY_REQUEST_SYNC_FRAME,0)})}
    }
    fun next():ByteArray? {
        val info=MediaCodec.BufferInfo()
        repeat(12){
            val i=codec.dequeueOutputBuffer(info,0)
            if(i==MediaCodec.INFO_TRY_AGAIN_LATER)return null
            if(i>=0){
                val data=try{
                    val buffer=codec.getOutputBuffer(i)!!
                    buffer.position(info.offset);buffer.limit(info.offset+info.size)
                    ByteArray(info.size).also{buffer.get(it)}
                }finally{codec.releaseOutputBuffer(i,false)}
                if(info.flags and MediaCodec.BUFFER_FLAG_CODEC_CONFIG!=0)config=data
                else if(data.isNotEmpty()){
                    if(info.flags and MediaCodec.BUFFER_FLAG_KEY_FRAME!=0){
                        needKey=false;return config+data
                    }
                    if(!needKey)return data
                }
            }
        }
        return null
    }
    fun close(){runCatching{codec.stop()};runCatching{codec.release()};surface.release()}
}

object Windows {
    private const val RETAIN=300000L
    private const val MIRROR="org.cirnobox.riox.projection"
    private val active=mutableSetOf<String>()
    private fun disconnect(peer:String){
        if(active.remove(peer)&&active.isEmpty())runCatching{Access.agent?.panel(true)}
    }
    private var round=0
    private var serial=0
    private val slots=linkedMapOf<Int,Slot>()
    private val now get()=SystemClock.elapsedRealtime()
    private val locked get()=Bridge.app.getSystemService(KeyguardManager::class.java).isDeviceLocked
    private class Slot(val peer:String,val display:Int,var app:String,var video:Encoder,val agent:IDisplay?,val screen:VirtualDisplay?=null,val desktop:Boolean=false){
        var version=++serial
        var last=SystemClock.elapsedRealtime()
        var current=app
        var paused=false
        var visible=false
        var ready=false
        var icon=false
        var detached=false
        var reconnect=false
        var down=0L
        var lastResize=0L
        var interval=0L
        var lastFrame=0L
        val uid get()=Bridge.catalog[current]?.uid?:0
        val id get()=(uid.toLong() shl 32) or display.toLong()
        fun reset(){ready=false;icon=false;video.reset();version=++serial}
        fun cancel(){
            if(down!=0L)runCatching{touch(MotionEvent.ACTION_CANCEL,0f,0f)}
            down=0
        }
        fun touch(action:Int,x:Float,y:Float){
            val t=SystemClock.uptimeMillis()
            if(action==MotionEvent.ACTION_DOWN)down=t
            if(down==0L)return
            val ev=MotionEvent.obtain(down,t,action,x,y,0)
            ev.source=InputDevice.SOURCE_TOUCHSCREEN
            try{inject(ev)}finally{ev.recycle()}
            if(action==MotionEvent.ACTION_UP||action==MotionEvent.ACTION_CANCEL)down=0
        }
        fun inject(ev:InputEvent){
            if(agent?.input(display,ev)!=true)Bridge.message("系统拒绝输入，请检查模拟输入权限")
        }
        fun key(code:Int,down:Boolean){
            if(code==0)return
            val t=SystemClock.uptimeMillis()
            inject(KeyEvent(t,t,if(down)0 else 1,code,0,0,KeyCharacterMap.VIRTUAL_KEYBOARD,0,0,InputDevice.SOURCE_KEYBOARD))
        }
        fun detach(){detached=true;cancel();last=SystemClock.elapsedRealtime();ready=false}
        fun close(){
            cancel();runCatching{agent?.release(display);screen?.release()};video.close()
        }
    }
    private fun dpi(w:Int)=(w*0.40).toInt().coerceIn(160,480)
    // Match the desktop decoder's per-session window and pixel bounds.
    private fun capacity(peer:String,w:Int,h:Int,replacing:Int?=null){
        val rest=slots.values.filter{it.peer==peer&&it.display!=replacing}
        check(rest.size<64&&rest.sumOf{it.video.w.toLong()*it.video.h}+w.toLong()*h<=48000000L){
            "视频编码资源已达上限，请关闭其他窗口或降低分辨率"
        }
    }
    private fun encoder(w:Int,h:Int):Encoder=try{Encoder(w,h)}catch(e:Exception){
        throw IllegalStateException("视频编码资源不足或不支持此尺寸，请关闭其他窗口后重试",e)
    }
    @Synchronized fun open(peer:String,pkg:String,desktop:Boolean=false):String{
        require(!locked){"请先解锁手机"}
        val info=Bridge.catalog[pkg]?:error("此应用未发布")
        require(Bridge.allowed(pkg)){"应用已被排除"}
        val agent=Access.agent?:error("请连接 Shizuku 或 Root 显示服务")
        slots.values.firstOrNull{it.peer==peer && it.app==pkg}?.let{
            it.detached=false;it.paused=false;it.last=now;it.reset();agent.launch(it.display,info.component);return "OK"
        }
        if(desktop)capacity(peer,1600,900) else capacity(peer,720,1280)
        val video=if(desktop)encoder(1600,900) else encoder(720,1280)
        var id=-1
        try{
            id=agent.create(video.surface,video.w,video.h,if(desktop)200 else dpi(video.w),desktop)
            require(id>0){"系统无法创建更多虚拟显示器"}
            agent.launch(id,info.component)
            val slot=Slot(peer,id,pkg,video,agent,null,desktop)
            slots[id]=slot
            Bridge.message("已启动 ${info.label}")
            return "OK"
        }catch(t:Throwable){
            if(id>0)runCatching{agent.release(id)}
            video.close();throw t
        }
    }
    @Synchronized fun openMessage(peer:String,pkg:String,intent:android.app.PendingIntent){
        if(locked || peer !in Bridge.grants || !Bridge.allowed(pkg))return
        val s=slots.values.find{it.peer==peer&&it.app==pkg&&!it.detached}?:return
        val options=android.app.ActivityOptions.makeBasic().setLaunchDisplayId(s.display)
        intent.send(Bridge.app,0,null,null,null,null,options.toBundle())
    }
    @Synchronized fun mirror(peer:String,projection:MediaProjection){
        val m=Bridge.app.resources.displayMetrics
        val ratio=minOf(1f,1600f/maxOf(m.widthPixels,m.heightPixels))
        val w=(m.widthPixels*ratio).toInt() and -2
        val h=(m.heightPixels*ratio).toInt() and -2
        capacity(peer,w,h)
        val v=encoder(w,h)
        projection.registerCallback(object:MediaProjection.Callback(){
            override fun onStop(){endMirror()}
        },Handler(Looper.getMainLooper()))
        try {
            val d=projection.createVirtualDisplay("Riox",v.w,v.h,m.densityDpi,DisplayManager.VIRTUAL_DISPLAY_FLAG_AUTO_MIRROR,v.surface,null,null)
            slots[d.display.displayId]=Slot(peer,d.display.displayId,MIRROR,v,null,d)
        }catch(t:Throwable){v.close();throw t}
    }
    @Synchronized fun endMirror(){slots.values.filter{it.screen!=null}.forEach{stop(it.display)}}
    @Synchronized fun stop(id:Int){val slot=slots.remove(id)?:return
        slot.close()
        if(slots.values.none{it.peer==slot.peer&&!it.detached})disconnect(slot.peer)}
    @Synchronized fun list()=slots.values.map{it.display to (Bridge.catalog[it.current]?.label?:"系统投屏")}
    @Synchronized fun reap(){slots.values.filter{now-it.last>RETAIN||it.peer !in Bridge.grants||it.agent?.asBinder()?.isBinderAlive==false}.forEach{stop(it.display)}}
    @Synchronized fun lost(peer:String){slots.values.filter{it.peer==peer}.forEach{it.cancel();it.paused=false;it.reconnect=true;it.reset()};disconnect(peer)}
    private fun keycode(v:Int)=when(v){
        in 65..90 -> KeyEvent.KEYCODE_A+v-65
        in 48..57 -> KeyEvent.KEYCODE_0+v-48
        8->67;9->61;13->66;16->59;17->113;18->57;27->4;32->62;37->21;38->19;39->22;40->20;46->112;else->0
    }
    private fun input(s:Slot,a:Int,x:Int,y:Int,v:Int,version:Int){
        if(s.detached||version!=s.version)return
        when(a){
            9,12 -> s.detach()
            10 -> {s.cancel();s.paused=true}
            11 -> {s.paused=false;s.reset()}
            14 -> s.interval=v.coerceIn(0,10)*1000L
            7 -> s.cancel()
            else -> {
                if(!s.visible||s.agent==null||!s.ready||s.paused||locked)return
                when(a){
                    in 1..3 -> if(x in 0..65535&&y in 0..65535)s.touch(when(a){1->2;2->0;else->1},x*(s.video.w-1)/65535f,y*(s.video.h-1)/65535f)
                    4 -> {val k=if(v>0)19 else 20;s.key(k,true);s.key(k,false)}
                    5,6 -> s.key(keycode(v),a==5)
                    13 -> if(Character.isValidCodePoint(v)&&v>=32){
                        val events=KeyCharacterMap.load(KeyCharacterMap.VIRTUAL_KEYBOARD).getEvents(Character.toChars(v))
                        if(events!=null)events.forEach{s.inject(it)}
                        else Bridge.commit(s.display,String(Character.toChars(v)))
                    }
                    8 -> if(x in 256..4096&&y in 256..4096&&now-s.lastResize>350){
                        val w=x and -2;val h=y and -2
                        if(w==s.video.w&&h==s.video.h)return
                        capacity(s.peer,w,h,s.display)
                        val n=encoder(w,h)
                        try{check(s.agent.resize(s.display,n.surface,w,h,dpi(w)))}catch(t:Throwable){n.close();throw t}
                        s.video.close();s.video=n;s.reset();s.lastResize=now
                    }
                }
            }
        }
    }
    @Synchronized fun frame(peer:String,data:ByteArray):ByteArray {
        val request=DataInputStream(data.inputStream())
        require(request.readInt()==0x52495832)
        val caps=request.readInt()
        require(caps and 2!=0){"接收端请启用 H.264 或自动编码"}
        val mine=slots.values.filter{it.peer==peer}
        val control=mine.none{it.screen!=null&&!it.detached}
        val canSee=!locked
        val jumps=mutableListOf<String>()
        for(s in mine){
            if(s.detached)continue
            s.last=now
            run {
                val pkg=if(s.agent==null)MIRROR else runCatching{s.agent.top(s.display).substringBefore('/')}.getOrDefault("")
                val top=if(s.desktop && s.app=="home:"+pkg)s.app else pkg
                val visible=canSee && (top==MIRROR||Bridge.allowed(s.app)&&Bridge.allowed(top))
                if(visible&&s.current!=top){
                    if(!s.desktop&&top!=s.app&&mine.none{it.app==top})jumps.add(top)
                    s.current=top;s.reconnect=true;s.reset()
                }
                if(!visible&&s.visible){s.cancel();s.reconnect=true;s.reset()}
                if(visible&&s.reconnect){
                    s.video.close()
                    val v=encoder(s.video.w,s.video.h)
                    try{
                        if(s.agent!=null)check(s.agent.resize(s.display,v.surface,v.w,v.h,if(s.desktop)200 else dpi(v.w)))
                        else s.screen?.surface=v.surface
                        s.video=v;s.reconnect=false;s.reset()
                    }catch(t:Throwable){v.close();stop(s.display);throw t}
                }
                s.visible=visible
            }
        }
        repeat(request.readInt().also{require(it in 0..512)}){
            val id=request.readLong();val a=request.readInt();val x=request.readInt();val y=request.readInt();val v=request.readInt();val ver=request.readInt()
            mine.find{it.id==id}?.let{ s->runCatching{input(s,a,x,y,v,ver)}.onFailure{Bridge.message(it.message?:"输入失败")}}
        }
        val showing=mine.filter{it.visible&&!it.detached}.take(64)
        var target:Slot?=null;var image:ByteArray?=null
        for(i in showing.indices){
            val s=showing[(round+i)%showing.size]
            if(s.paused)continue
            if(s.interval!=0L&&now-s.lastFrame<s.interval)continue
            val bytes=s.video.next()?:continue
            target=s;image=bytes;s.ready=true;s.lastFrame=now;round=(round+i+1)%showing.size;break
        }
        if(showing.any{it.ready&&it.agent!=null&&!it.paused}){
            if(active.add(peer)&&Bridge.flag("dark")&&runCatching{Access.agent?.panel(false)}.getOrNull()!=true)
                Bridge.message("系统不支持自动关闭物理屏幕")
        }else if(showing.isEmpty())disconnect(peer)
        val side=if(control&&caps and (1 shl 19)!=0)showing.filter{it.ready&&it.uid>0}else emptyList()
        val meta=payload{
            writeInt(0x52495832)
            val flags=(if(control)1 else 0) or (caps and 0x110000) or (if(side.isEmpty())0 else 1 shl 19)
            writeInt(flags)
            if(side.isNotEmpty())writeLong(System.nanoTime()/1000)
            writeInt(showing.size)
            for(s in showing){
                writeLong(s.id);writeInt(s.version);text(s.current);text(Bridge.catalog[s.current]?.label?:"Android")
                writeInt(s.video.w);writeInt(s.video.h);writeInt(if(target==s)2 else if(s.ready)1 else 0);writeInt(2)
                if(flags and 0x10000!=0){
                    val icon=if(!s.icon)Bridge.icon(s.current,if(flags and 0x100000!=0)128 else 48)else null
                    writeInt(if(icon==null)0 else 1);if(icon!=null){write(icon);s.icon=true}
                }
            }
        }
        for(pkg in jumps.distinct())runCatching{open(peer,pkg)}
        return payload{
            writeInt(side.size);for(s in side){writeInt(s.uid);text(s.current)}
            field(meta);image?.let{field(it)}
        }
    }
}
