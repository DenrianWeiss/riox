package org.cirnobox.riox

import android.app.*
import android.content.*
import android.database.MatrixCursor
import android.media.*
import android.media.projection.MediaProjection
import android.net.Uri
import android.os.*
import android.provider.OpenableColumns
import java.io.File
import java.util.concurrent.*

class Files:ContentProvider(){
    override fun onCreate()=true
    private fun file(uri:Uri):File{
        val base=context!!.filesDir.canonicalFile
        val path=File(base,uri.pathSegments.joinToString("/")).canonicalFile
        check(path.path.startsWith(base.path+"/Riox-")&&path.isFile)
        return path
    }
    override fun openFile(uri:Uri,mode:String):ParcelFileDescriptor{
        require(mode=="r")
        return ParcelFileDescriptor.open(file(uri),ParcelFileDescriptor.MODE_READ_ONLY)
    }
    override fun getType(uri:Uri)=android.webkit.MimeTypeMap.getSingleton().getMimeTypeFromExtension(file(uri).extension) ?: "application/octet-stream"
    override fun query(uri:Uri,projection:Array<out String>?,selection:String?,args:Array<out String>?,sort:String?):MatrixCursor{
        val f=file(uri)
        return MatrixCursor(arrayOf(OpenableColumns.DISPLAY_NAME,OpenableColumns.SIZE)).apply{addRow(arrayOf(f.name,f.length()))}
    }
    override fun delete(uri:Uri,sel:String?,args:Array<out String>?)=0
    override fun update(uri:Uri,v:ContentValues?,sel:String?,args:Array<out String>?)=0
    override fun insert(uri:Uri,v:ContentValues?):Uri?=null
}
object Transfers {
    @Volatile var projection:MediaProjection?=null
    private val audio=ConcurrentHashMap<Int,AudioRecord>()
    fun endAudio(){
        audio.keys.toList().forEach{uid->runCatching{audio.remove(uid)?.release()}}
    }
    private val clipboard get()=Bridge.app.getSystemService(ClipboardManager::class.java)
    @Volatile var foreground:Activity?=null
    private data class Offer(val peer:String,val bytes:ByteArray)
    private val staged=java.util.concurrent.atomic.AtomicReference<Offer?>()
    @Volatile private var lastClip:Long?=null
    fun setText(text:String){clipboard.setPrimaryClip(ClipData.newPlainText("Riox",text))}
    fun share(intent:Intent,peer:String,finish:()->Unit){
        val files=if(intent.action==Intent.ACTION_SEND_MULTIPLE)intent.getParcelableArrayListExtra<Uri>(Intent.EXTRA_STREAM).orEmpty()
            else listOfNotNull(intent.getParcelableExtra<Uri>(Intent.EXTRA_STREAM))
        Bridge.io.execute{
            var tmp:File?=null
            runCatching{
                require(peer in Bridge.grants && Bridge.flag("clip"))
                val bytes=if(files.isEmpty()){
                    val text=intent.getCharSequenceExtra(Intent.EXTRA_TEXT)?:error("没有可发送的内容")
                    ("t"+text).toByteArray().also{require(it.size<=16777216)}
                }else{
                    val base=File(Bridge.app.cacheDir,"send-"+System.nanoTime()).apply{mkdirs();tmp=this}
                    val paths=files.mapIndexed{i,uri->
                        require(uri.scheme=="content" && uri.authority!=Bridge.app.packageName+".files")
                        val resolver=Bridge.app.contentResolver
                        val original=resolver.query(uri,arrayOf(OpenableColumns.DISPLAY_NAME),null,null,null)?.use{if(it.moveToFirst())it.getString(0)else null}
                        val name=original?.replace(Regex("[/\\\\\\p{Cntrl}]"),"_")?.take(150)?.takeUnless{it.isBlank()||it=="."||it==".."}?:"file-$i"
                        val f=File(base,name);check(f.createNewFile())
                        resolver.openInputStream(uri)!!.use{input->f.outputStream().use{input.copyTo(it)}}
                        f.path
                    }
                    ("f"+paths.joinToString("\n")).toByteArray()
                }
                staged.set(Offer(peer,bytes))
                Bridge.message("已准备发送，请在接收端的融合窗口中粘贴")
            }.onFailure{tmp?.deleteRecursively();Bridge.message("无法读取所选文件")}
            Bridge.main.post{finish()}
        }
    }
    private fun write(data:ByteArray){
        val body=data.copyOfRange(1,data.size)
        if(data.first().toInt()==116){setText(body.decodeToString());return}
        val files=if(data.first().toInt()==112){
            val d=File(Bridge.app.filesDir,"Riox-"+System.nanoTime()).apply{mkdirs()}
            listOf(File(d,"image.png").apply{writeBytes(body)})
        }else body.decodeToString().lines().filter{it.isNotBlank()}.map{File(it)}.filter{it.isFile}
        val uri=files.map{f->
            val path=f.relativeTo(Bridge.app.filesDir).path
            require(path.startsWith("Riox-"))
            Uri.Builder().scheme("content").authority("${Bridge.app.packageName}.files").path(path).build()
        }
        val clip=ClipData.newUri(Bridge.app.contentResolver,"Riox",uri.first())
        uri.drop(1).forEach{clip.addItem(ClipData.Item(it))};clipboard.setPrimaryClip(clip)
    }
    fun handle(op:String,key:String,data:ByteArray):ByteArray{
        val ok="OK".toByteArray();val no=byteArrayOf()
        when(op){
            "clipRead"->{
                if(!Bridge.flag("clip"))return no
                val offer=staged.get()
                if(offer!=null&&offer.peer==key&&staged.compareAndSet(offer,null)){
                    lastClip=clipboard.primaryClipDescription?.timestamp
                    return byteArrayOf(33)+offer.bytes
                }
                val clip=clipboard.primaryClip?:return no
                val stamp=clip.description.timestamp
                if(lastClip==stamp)return no
                lastClip=stamp
                val item=clip.getItemAt(0)
                if(item.text!=null)return ("t"+item.text).toByteArray()
                if(item.uri!=null&&clip.description.hasMimeType("image/png")){
                    val image=Bridge.app.contentResolver.openInputStream(item.uri!!)!!.use{stream->
                        val bytes=java.io.ByteArrayOutputStream()
                        val buf=ByteArray(65536)
                        while(bytes.size()<=16777216){
                            val n=stream.read(buf)
                            if(n<0)break
                            bytes.write(buf,0,n)
                        }
                        bytes.toByteArray()}
                    if(image.size<=16777216)return byteArrayOf(112)+image
                }
                return no
            }
            "clipWrite"->{if(!Bridge.flag("clip"))return no;write(data);lastClip=clipboard.primaryClipDescription?.timestamp}
            "confirm"->{
                val a=foreground?:return no
                val wait=CountDownLatch(1);var approved=false
                Bridge.main.post{AlertDialog.Builder(a).setTitle("大文件传输").setMessage(data.decodeToString())
                    .setPositiveButton("允许"){_,_->approved=true;wait.countDown()}.setNegativeButton("取消"){_,_->wait.countDown()}.show()}
                if(!wait.await(30,TimeUnit.SECONDS)||!approved)return no
            }
            "audio"->{
                if(!Bridge.flag("sound"))return no
                val capture=AudioPlaybackCaptureConfiguration.Builder(projection?:return no).addMatchingUid(key.toInt()).build()
                val fmt=AudioFormat.Builder().setEncoding(AudioFormat.ENCODING_PCM_16BIT).setSampleRate(48000).setChannelMask(AudioFormat.CHANNEL_IN_STEREO).build()
                val rec=AudioRecord.Builder().setAudioPlaybackCaptureConfig(capture).setAudioFormat(fmt).setBufferSizeInBytes(38400).build()
                try{
                    rec.startRecording()
                    check(rec.recordingState==AudioRecord.RECORDSTATE_RECORDING)
                }catch(t:Throwable){rec.release();throw t}
                audio.put(key.toInt(),rec)?.release()
            }
            "pcm"->{val rec=audio[key.toInt()]?:return no;val b=ByteArray(3840);return b.copyOf(rec.read(b,0,b.size,AudioRecord.READ_NON_BLOCKING).coerceAtLeast(0))}
            "silence"->audio.remove(key.toInt())?.release()
        }
        return ok
    }
}
