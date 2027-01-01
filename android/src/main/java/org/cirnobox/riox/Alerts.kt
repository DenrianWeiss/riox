package org.cirnobox.riox

import android.app.*
import android.content.*
import android.service.notification.NotificationListenerService
import android.service.notification.StatusBarNotification
import android.security.keystore.*
import java.security.KeyStore
import javax.crypto.*
import javax.crypto.spec.GCMParameterSpec

class Dismiss:BroadcastReceiver(){
    override fun onReceive(context:Context,intent:Intent){
        Bridge.init(context)
        val tag=intent.getStringExtra("tag")?:return
        Bridge.io.execute{Bridge.rpc("closed",tag)}
    }
}
class Alerts:NotificationListenerService(){
    override fun onListenerConnected(){Bridge.init(this);active=this;refresh()}
    override fun onListenerDisconnected(){active=null;refresh()}
    override fun onNotificationPosted(sbn:StatusBarNotification){if(sbn.packageName!=packageName)refresh()}
    override fun onNotificationRemoved(sbn:StatusBarNotification){if(sbn.packageName!=packageName)refresh()}
    companion object {
        @Volatile private var active:Alerts?=null
        private val key by lazy {
            val ks=KeyStore.getInstance("AndroidKeyStore").apply{load(null)}
            (ks.getKey("riox-history",null) as? SecretKey)?:KeyGenerator.getInstance("AES","AndroidKeyStore").apply{
                init(KeyGenParameterSpec.Builder("riox-history",KeyProperties.PURPOSE_ENCRYPT or KeyProperties.PURPOSE_DECRYPT)
                    .setBlockModes(KeyProperties.BLOCK_MODE_GCM).setEncryptionPaddings(KeyProperties.ENCRYPTION_PADDING_NONE).build())
            }.generateKey()
        }
        private fun field(s:String):String="${s.toByteArray().size}:$s"
        private fun stable(n:StatusBarNotification)=n.postTime.toString()+"|"+n.key
        fun refresh(){
            Bridge.io.execute {
                val data=StringBuilder()
                if(Bridge.flag("send"))runCatching {
                    val listener=active?:return@runCatching
                    for(n in listener.activeNotifications.take(128)){
                        if(n.packageName==listener.packageName||n.isOngoing||n.notification.flags and Notification.FLAG_GROUP_SUMMARY!=0)continue
                        val extras=n.notification.extras
                        val title=extras.getCharSequence(Notification.EXTRA_TITLE)?.toString().orEmpty().take(450)
                        val body=(extras.getCharSequence(Notification.EXTRA_BIG_TEXT)?:extras.getCharSequence(Notification.EXTRA_TEXT))?.toString().orEmpty().take(1800)
                        val name=Bridge.catalog[n.packageName]?.label?:n.packageName
                        if(title.isNotEmpty()||body.isNotEmpty())data.append(field(stable(n))+field(name.take(120))+field(title)+field(body))
                    }
                }
                Bridge.rpc("notes",data.toString())
            }
        }
        fun handle(op:String,tag:String,data:ByteArray):ByteArray{
            val ctx=Bridge.app
            val nm=ctx.getSystemService(NotificationManager::class.java)
            when(op){
                "seal"->{val cipher=Cipher.getInstance("AES/GCM/NoPadding");cipher.init(Cipher.ENCRYPT_MODE,key);return cipher.iv+cipher.doFinal(data)}
                "unseal"->{val cipher=Cipher.getInstance("AES/GCM/NoPadding");cipher.init(Cipher.DECRYPT_MODE,key,GCMParameterSpec(128,data,0,12));return cipher.doFinal(data,12,data.size-12)}
                "openNotice"->{
                    val key=data.decodeToString()
                    Bridge.io.execute{
                        if(!Bridge.flag("send")||!Bridge.flag("linkNotices",true)||tag !in Bridge.grants)return@execute
                        val n=active?.activeNotifications?.firstOrNull{stable(it)==key}?:return@execute
                        val pkg=n.packageName
                        if(!Bridge.allowed(pkg)||n.user!=android.os.Process.myUserHandle())return@execute
                        runCatching{
                            Windows.open(tag,pkg)
                            val launch=n.notification.contentIntent
                            // Never run a service, broadcast, action button, or a different app's intent.
                            if(android.os.Build.VERSION.SDK_INT>=31 && launch!=null &&
                                launch.isActivity && launch.creatorPackage==pkg){
                                Windows.openMessage(tag,pkg,launch)
                            }
                        }.onFailure{Bridge.message("无法在独立窗口打开通知，请在手机上查看")}
                    }
                }
                "dismiss"->active?.let{listener->listener.activeNotifications.find{stable(it)==data.decodeToString()&&it.packageName!=ctx.packageName}?.let{listener.cancelNotification(it.key)}}
                "withdraw"->nm.cancel(data.decodeToString(),2)
                "show"->{
                    val fields=data.decodeToString().split("\n",limit=4)
                    nm.createNotificationChannel(NotificationChannel("alerts","已配对设备通知",NotificationManager.IMPORTANCE_DEFAULT))
                    val gone=Intent(ctx,Dismiss::class.java).putExtra("tag",tag).setIdentifier(tag)
                    val show=Intent(ctx,MainActivity::class.java).putExtra("history",true)
                    nm.notify(tag,2,Notification.Builder(ctx,"alerts").setSmallIcon(R.drawable.riox)
                        .setContentTitle(fields[1]+" — "+fields[0]).setContentText(fields[2])
                        .setStyle(Notification.BigTextStyle().bigText(fields[2]+"\n"+fields[3]))
                        .setDeleteIntent(PendingIntent.getBroadcast(ctx,0,gone,PendingIntent.FLAG_IMMUTABLE))
                        .setContentIntent(PendingIntent.getActivity(ctx,1,show,PendingIntent.FLAG_IMMUTABLE)).build())
                }
            }
            return byteArrayOf()
        }
    }
}
