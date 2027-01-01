/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#include "muse_lang.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "muse_text.h"
#include "sdkconfig.h"
#if !CONFIG_MUSE_UI_FREEINK
#include "lvgl.h"
#endif

/*
 * A translation is looked up by its English text, so a caption the code
 * changes falls back to English rather than to the wrong words.
 * test_muse_lang.py checks that each English text is still in the code, that
 * a translation keeps its format conversions and status names the English's
 * case, and that every letter is one its fonts have. A language adds its
 * tables, the Montserrat sizes its letters need and a Kconfig choice. The
 * touch boards' settings pages (muse_settings_ui.c) are translated in
 * Brazilian Portuguese only; their text goes through muse_lang_menu.
 */
typedef struct {
    const char *en, *text;
} muse_lang_entry_t;

#if CONFIG_MUSE_BAMBU175 && !CONFIG_MUSE_UI_LANG_VI && !CONFIG_MUSE_UI_LANG_PT_BR
/* Waveshare 1.75 (ning's board, CONFIG_MUSE_UI_LANG_EN): the call and
 * voice-note captions in Chinese, looked up by their English text like
 * the VI/PT tables above, so the English source strings (and the
 * VI/PT entries keyed on them) stay intact. Only strings that reach
 * the screen through muse_lang_status/muse_lang_message belong here;
 * the CJK font covers U+4E00-9FFF and U+3000-30FF but not U+2026, so
 * no ellipsis. Settings/menu text is not covered here. */
static const muse_lang_entry_t ZH[] = {
    /* Live call (muse_voice.c, muse_voice_call*.c*) */
    { "Ending call", "正在挂断" },
    { "Call ended", "通话结束" },
    { "CALL ENDED", "通话结束" },
    { "CALL ENDED: ALL QUIET", "通话结束，太安静了" },
    { "MUSE ENDED THE CALL", "Muse 挂断了" },
    { "CALL FAILED", "通话失败" },
    { "CALL TIME LIMIT", "通话到时了" },
    { "LOST CONNECTION TO MUSE", "和 Muse 断开了" },
    { "CAN'T REACH MUSE", "连不上 Muse" },
    { "MUSE NOT SET UP", "Muse 还没设置" },
    /* Voice notes (muse_voice.c) */
    { "Didn't catch that", "没听清，再说一遍" },
    { "DIDN'T CATCH THAT", "没听清，再说一遍" },
    { "Hold to talk", "按住说话" },
    { "Record a longer note", "录久一点再松开" },
    { "Set up Muse first", "先设置 Muse" },
    { "No Wi-Fi", "没有 Wi-Fi" },
    { "Can't reach Muse", "连不上 Muse" },
    { "Open Muse app", "打开 Muse 应用" },
    { "Couldn't record", "没录上，再试一次" },
    { "Saved for your phone", "已保存，等手机发送" },
    { "Muse has an answer", "Muse 有回复了" },
    { "Notes still waiting to send", "还有留言没发出去" },
    { "Couldn't save the note", "留言没存上" },
    { "Saved, will try again", "已保存，稍后重试" },
    { "Saved, sends when online", "已保存，有网就发送" },
    { "Microphone error, try again", "麦克风出错，再试一次" },
    /* A turn that failed (muse_chat_session.cpp) */
    { "NO REPLY FROM MUSE", "Muse 没有回复" },
    { "MUSE STOPPED LISTENING", "Muse 停下了" },
    { "MUSE COULDN'T LISTEN", "Muse 没听清" },
    { "MUSE DIDN'T TAKE IT", "Muse 没收到" },
    { "INTERRUPTED", "已打断" },
    { "CANCELLED", "已取消" },
    { "REPLY TOO LONG", "回复太长" },
    { "REPLY TOO LONG: SEE MUSE APP", "回复太长，看 Muse 应用" },
    { "OUT OF MEMORY", "内存不够" },
    /* Presence state word (muse_ui.c) */
    { "Working", "工作中" },
    { "Needs approval", "需要批准" },
    { "Out of credits", "额度用完" },
    { "Options", "通知" },
    /* Captions/hints the firmware generates itself (muse_app/home/input/
     * ui/voice/wakeword/chat): shown through muse_lang_message, so the
     * English source stays for other boards and only ning's screen
     * reads Chinese. Format conversions kept. */
    { "Waking up...", "正在醒来..." },
    { "ASKING MUSE...", "正在问 Muse..." },
    { "CONNECTING TO MUSE...", "正在连接 Muse..." },
    { "WAITING FOR MUSE...", "等 Muse 回复..." },
    { "LISTENING...", "正在听..." },
    { "HEY MUSE HEARD - SPEAK NOW", "听到了，请说话" },
    { "Low battery", "电量低" },
    { "Battery empty, turning off", "没电了，正在关机" },
    { "Unplug first", "先拔掉电源" },
    { "Goodbye!", "再见" },
    { "Couldn't power off", "关机失败" },
    { "RESTARTING...", "正在重启..." },
    { "Resetting...", "正在重置..." },
    { "RESETTING MUSE...", "正在重置 Muse..." },
    { "Hold to power off", "按住关机" },
    { "Hold the screen to talk", "按住屏幕说话" },
    { "Not now", "现在不行" },
    { "No reply yet", "还没有回复" },
    { "Speaker on", "扬声器开" },
    { "Speaker off", "扬声器关" },
    { "Hold to mute", "按住静音" },
    { "Hold to unmute", "按住取消静音" },
    { "%s: muted", "%s：已静音" },
    { "Set by phone", "手机设置" },
    { "Set by bench", "调试设置" },
    { "Phone setup: %s", "手机设置：%s" },
    { "Phone setup on", "手机设置已开" },
    { "Phone setup off", "手机设置已关" },
    { "HOLD 5S: RESET MUSE / 10S: WEATHERXM", "按住5秒重置 Muse，10秒进 WeatherXM" },
    { "RELEASE: RESET MUSE / HOLD 10S: WEATHERXM", "松开重置 Muse，按住10秒进 WeatherXM" },
    { "BOOTING WEATHERXM...", "正在启动 WeatherXM..." },
    { "BOOTING %s...", "正在启动 %s..." },
    { "BOOT SWITCH FAILED", "切换启动失败" },
    /* Turn/call failures reaching the caption (chat_session/link/voice) */
    { "REPLY INCOMPLETE", "回复不完整" },
    { "SETTINGS CHANGED", "设置已更改" },
    { "REPLY BUFFER LIMIT - TRY AGAIN", "回复太长，再试一次" },
    { "MAY HAVE SENT - SEE MUSE APP", "可能已发送，看 Muse 应用" },
    { "COULDN'T SEND A SAVED NOTE", "保存的留言没发出去" },
    { "Saved note: will try again", "留言已保存，稍后重试" },
    { "MUSE DIDN'T TAKE THE CALL", "Muse 没接通话" },
    { "MUSE DIDN'T ANSWER", "Muse 没回应" },
    { "TAKING A PHOTO", "正在拍照" },
    { "PHOTO TAKEN", "拍好了" },
    /* State label names (muse_ui MODE_NAMES / idle / link / power),
     * read through muse_lang_status, which only looks in this table. */
    { "Waking up", "正在醒来" },
    { "Ready", "Ready"   /* 1.0.14 (ning): shows Ready, not the Chinese word */ },
    { "Error", "出错了" },
    { "Goodbye", "再见" },
    { "Wi-Fi off", "Wi-Fi 已关" },
    { "Set up Wi-Fi", "设置 Wi-Fi" },
    { "Reconnecting", "重新连接中" },
    { "Connecting", "连接中" },
    { "Disconnected", "已断开" },
    { "App connected", "应用已连接" },
    { "Set up Muse", "先设置 Muse" },
    { "USB power", "USB 供电" },
    { "Charging %d%%", "充电中 %d%%" },
    { "Battery %d%%", "电量 %d%%" },
    /* Server activity_text on the state label (muse_state_set_presence):
     * known phrases keep their detail; anything else English falls
     * back to the presence word there, never shown as English. */
    { "Thinking", "思考中" },
    { "Responding", "回复中" },
    { "Writing", "写作中" },
    { "Searching", "搜索中" },
    { "Searching the web", "正在上网查" },
    { "Running a command", "正在运行命令" },
    { "Running commands", "正在运行命令" },
    { "Reading files", "正在读文件" },
    { "Editing files", "正在改文件" },
    { "Making something", "正在制作" },
    { "Waiting for approval", "等你批准" },
    { "Needs your approval", "需要你批准" },
    { "Idle", "Ready"   /* 1.0.14 (ning): shows Ready, not the Chinese word */ },
    { "Online", "Ready"   /* 1.0.14 (ning): shows Ready, not the Chinese word */ },
    { "Completed", "做完了" },
    { "Failed", "失败了" },
    /* Choice card status lines (muse_options_result detail and the
     * options UI fallbacks), translated at display. */
    { "Choose an option", "选一个" },
    { "Answer selected", "已选好" },
    { "Sending answer...", "正在发送回答..." },
    { "Continue in the Muse app", "在 Muse 应用里继续" },
    { "Check the Muse app before answering again.", "先看 Muse 应用，再重新回答" },
    { "No acknowledgement. Check the Muse app.", "没收到确认，看 Muse 应用" },
    { "Answer sent. Saving selection...", "已发送，正在保存选择..." },
    { "Answer sent. Selection could not be saved.", "已发送，选择没保存上" },
    { "Answer sent. Check selection in the Muse app.", "已发送，在 Muse 应用里看选择" },
    { "Answer sent. Saving selection timed out.", "已发送，保存选择超时" },
    { "Answered in the Muse app.", "已在 Muse 应用里回答" },
    { "Out of memory. Try again.", "内存不够，再试一次" },
    { "Muse is busy. Try again.", "Muse 正忙，再试一次" },
    { "Muse isn't reachable yet. Try again.", "还连不上 Muse，再试一次" },
    { "Reconnect and continue in the Muse app.", "重新连接，在 Muse 应用里继续" },
    { "Connection lost. Continue in the Muse app.", "连接断了，在 Muse 应用里继续" },
};

static const char *zh_lookup(const char *en)
{
    for (size_t i = 0; i < sizeof(ZH) / sizeof(ZH[0]); i++) {
        if (!strcmp(ZH[i].en, en)) {
            return ZH[i].text;
        }
    }
    return en;
}

/* v25: the Settings pages in Chinese (ning: "把设置汉化"). Looked up
 * by English text through muse_lang_menu, same as ZH above; a string
 * with no entry falls back to English rather than the wrong words.
 * Format conversions are kept. No ellipsis character (the CJK font
 * lacks U+2026): "..." stays three dots. Proper nouns (Wi-Fi, Muse,
 * Bluetooth is 蓝牙, SDK, VM, MAC, IP, HA) stay as they are. */
static const muse_lang_entry_t ZH_MENU[] = {
    /* Home rows and page titles */
    { "Settings", "控制中心" },   /* test 1.0: the pull-down is the control centre */
    { "Sound", "声音" },
    { "Display", "显示" },
    { "Talk", "说话" },
    { "Battery", "电池" },
    { "Bluetooth", "蓝牙" },
    { "Wi-Fi", "Wi-Fi" },
    { "Muse", "Muse" },
    { "About", "关于" },
    { "Developer", "开发者" },
    { "Passcode", "密码" },
    { "Watch face", "表盘" },
    { "Live call", "实时通话" },
    { "Appearance", "外观" },
    { "Avatar", "头像" },
    { "Screen clock", "息屏表盘" },
    { "Plugged clock", "插电常亮" },
    { "Clock style", "表盘模式" },
    { "Wireless update", "无线升级" },
    { "Printer page", "打印机状态页" },
    { "Auto rotation", "自动旋转" },
    { "Rotation mode", "旋转模式" },
    { "Printer HA", "HA打印机" },
    { "Printer token", "打印机令牌" },
    { "3D printer options", "3D打印机" },
    { "Fixed rotation angle", "固定旋转角度" },
    { "Where printer status comes from; needed when setting up the printer.",
      "打印机状态来源，设置打印机时需要填写" },
    { "Token for reading printer status; needed when setting up the printer.",
      "访问打印机状态的令牌，设置打印机时需要填写" },
    { "host:port of Home Assistant", "Home Assistant 地址:端口" },
    { "HA long-lived token; empty keeps current", "HA 长期令牌，留空保持不变" },
    { "Power off", "关机" },
    { "Restart", "重启" },
    { "Tap again", "再点一次" },
    { "Tap again to restart", "再点一次重启" },
    { "Restarting...", "正在重启..." },
    { "On", "开" },
    { "Off", "关" },
    { "None", "无" },
    { "Connected", "已连接" },
    { "Not connected", "未连接" },
    { "Not set", "未设置" },
    { "Not set up", "未设置" },
    { "Offline", "离线" },
    { "Connecting", "连接中" },
    { "Joining", "连接中" },
    { "Failed", "失败" },
    { "Not nearby", "不在附近" },
    { "Saved", "已保存" },
    { "Can't connect", "连不上" },
    { "Muted", "已静音" },
    { "Mic only", "只有麦克风" },
    { "No audio", "无音频" },
    { "Both", "两者" },
    { "Screen", "屏幕" },
    { "Button", "按键" },
    { "Ready", "Ready"   /* 1.0.14 (ning): shows Ready, not the Chinese word */ },
    { "Options", "通知" },
    { "Needs approval", "需要批准" },
    { "Working", "工作中" },
    { "No phone", "无手机" },
    { "Start", "开始" },
    { "End", "结束" },
    { "Never", "永不" },
    { "Always", "一直" },
    /* Sound page */
    { "Speaker", "扬声器" },
    { "Volume", "音量" },
    { "Mic gain", "麦克风增益" },
    { "Mic level", "麦克风电平" },
    { "Voice notes", "语音留言" },
    { "Wake word", "唤醒词" },
    { "Photo with voice notes", "留言带照片" },
    { "Text size", "字号" },
    { "Extra small", "特小" },
    { "Small", "小" },
    { "Medium", "中" },
    { "Large", "大" },
    { "Extra large", "特大" },
    { "Talk at arm's length: the bar should reach green (-30 to -15 dBFS) without going orange.",
      "在一臂距离说话：电平条应到绿色（-30 到 -15 dBFS），不要到橙色。" },
    { "Listens for \"Hey Muse\" so you can start a voice note without holding the talk button.",
      "听 \"Hey Muse\" 唤醒，不用按住说话键就能开始留言。" },
    { "Holding the talk button also takes a photo, which goes to Muse with your voice note.",
      "按住说话键时同时拍照，照片随语音留言一起发给 Muse。" },
    { "Off: hold yellow to talk live, release to listen; blue ends the call. On: hold yellow to send a voice note. Applies to the next call.",
      "关：按住黄键实时通话，松开听；蓝键挂断。开：按住黄键发语音留言。下次通话生效。" },
    /* Display page */
    { "Brightness", "亮度" },
    { "Notification time", "推送显示时长" },
    { "Screen timeout", "息屏时间" },
    { "Sleep now", "立即休眠" },
    { "Sleep when charged", "充满后休眠" },
    { "Lift to wake", "抬腕唤醒" },
    { "Face-down quiet", "扣放静音" },
    { "10 seconds", "10 秒" },
    { "30 seconds", "30 秒" },
    { "1 minute", "1 分钟" },
    { "2 minutes", "2 分钟" },
    { "5 minutes", "5 分钟" },
    { "1 min", "1 分钟" },
    { "2 min", "2 分钟" },
    { "5 min", "5 分钟" },
    { "Never keeps a lit screen on from when the charger reports full until USB is unplugged.",
      "选永不：充满后屏幕一直亮，直到拔掉 USB。" },
    { "Never keeps a lit screen on while USB is in and the battery is at 90% or more.",
      "选永不：插着 USB 且电量 90% 以上时屏幕一直亮。" },
    { "On USB the screen times out as on battery. Tap the screen, press a button or plug in USB to wake.",
      "插 USB 时息屏和用电池一样。点屏幕、按键或插 USB 唤醒。" },
    { "Lift to wake: lift and tilt the screen toward you. ",
      "抬腕唤醒：抬起并把屏幕朝向自己。" },
    { "Face-down quiet silences playback until you turn it back. ",
      "扣放静音：扣着放时静音，翻回来恢复。" },
    { "Motion controls use extra battery and cannot wake a powered-off device.",
      "动作控制更耗电，也唤不醒已关机的设备。" },
    { "Pixel Muse", "像素 Muse" },
    { "Size", "大小" },
    /* Talk page */
    { "Screen and button", "屏幕和按键" },
    { "Screen only", "只有屏幕" },
    { "Button only", "只有按键" },
    { "Hold Muse on the screen, or the %s button, to talk.",
      "按住屏幕上的 Muse，或 %s 键说话。" },
    { "Vibrate to talk", "说话震动" },
    { "A short buzz when Muse starts listening.", "Muse 开始听时短震一下。" },
    /* Passcode */
    { "Lock", "锁定" },
    { "After 5 min", "5 分钟后" },
    { "Screen off", "息屏时" },
    { "Sleep", "休眠" },
    { "Turn passcode on", "开启密码" },
    { "Change passcode", "修改密码" },
    { "Change code", "修改密码" },
    /* Bluetooth page */
    { "Phone setup", "手机设置" },
    { "Reset pairing", "重置配对" },
    { "Forget paired phones", "忘记已配对手机" },
    { "Paired", "已配对" },
    { "Waiting for pairing", "等待配对" },
    { "Visible as %s", "显示为 %s" },
    { "Phone connected\n%s", "手机已连接\n%s" },
    { "When on, Muse is visible to phones nearby. Set up Wi-Fi and your Muse account in the Muse app, or open tools/muse/ble_setup.html in Chrome, connect, and enter the code Muse shows to pair. Once set up, it takes Wi-Fi and account changes for 10 min after you turn it on.",
      "打开后，附近手机能看到 Muse。在 Muse 应用里设置 Wi-Fi 和账号，或在 Chrome 打开 tools/muse/ble_setup.html 连接并输入 Muse 显示的代码配对。设置好后，打开它 10 分钟内可改 Wi-Fi 和账号。" },
    /* Wi-Fi page */
    { "Scan for networks", "扫描网络" },
    { "Other network...", "其他网络..." },
    { "Other network", "其他网络" },
    { "Network name", "网络名" },
    { "Password", "密码" },
    { "Empty if it's open", "开放网络留空" },
    { "Saved networks", "已保存网络" },
    { "Tap to forget", "点按忘记" },
    { "Hidden", "隐藏" },
    { "saved", "已保存" },
    { "secured", "加密" },
    { "open", "开放" },
    { "saved  ", "已保存  " },
    { "saved ", "已保存 " },
    { "open  ", "开放  " },
    { "open ", "开放 " },
    { "No networks found", "没找到网络" },
    { "MAC address", "MAC 地址" },
    { "Wi-Fi is off", "Wi-Fi 已关" },
    { "No saved networks. Scan and pick one.", "没有已保存网络，扫描选一个。" },
    { "No saved network nearby\nLooking again within a minute",
      "附近没有已保存网络\n一分钟内再找" },
    { "Joining %s\n%s", "正在加入 %s\n%s" },
    { "Connected to %s\n%s", "已连接 %s\n%s" },
    { "Connected to %s\n%s  -  %d dBm", "已连接 %s\n%s  -  %d dBm" },
    { "Couldn't join %s\n%s", "加入 %s 失败\n%s" },
    { "Scanning...", "扫描中..." },
    { "Muse remembers up to 8 networks and joins the strongest one in range. Tap a saved one twice to forget it.",
      "Muse 最多记住 8 个网络，自动连信号最强的。已保存的点两次忘记。" },
    /* Proxy */
    { "PROXY", "代理" },
    { "Configure Proxy", "配置代理" },
    { "Proxy server", "代理服务器" },
    { "Host name or IP", "主机名或 IP" },
    { "Proxy port", "代理端口" },
    { "Proxy username", "代理用户名" },
    { "Proxy password", "代理密码" },
    { "Optional", "可选" },
    { "Server", "服务器" },
    { "Port", "端口" },
    { "Username", "用户名" },
    { "Save", "保存" },
    { "Saving...", "保存中..." },
    { "Save failed; try again", "保存失败，再试" },
    { "Busy or network forgotten; try again", "忙或网络已忘记，再试" },
    { "Check server, port and authentication", "检查服务器、端口和验证" },
    { "Manual: HTTP CONNECT", "手动：HTTP CONNECT" },
    { "Manual: SOCKS5", "手动：SOCKS5" },
    { "Invalid; select mode", "无效，选模式" },
    { "Cloud connections use this network's proxy. Local traffic stays direct.",
      "云端连接走这个网络的代理，本地流量直连。" },
    /* Muse page */
    { "Test connection", "测试连接" },
    { "SDK token", "SDK 令牌" },
    { "Muse server", "Muse 服务器" },
    { "VM ID", "VM ID" },
    { "Device token", "设备令牌" },
    { "Empty keeps the current one; a new one restarts", "留空保持不变，换新的会重启" },
    { "Empty for the default", "留空用默认" },
    { "Empty keeps the current one", "留空保持不变" },
    { "Resetting...", "重置中..." },
    { "Tap again to reset", "再点一次重置" },
    { "not paired", "未配对" },
    { "paired", "已配对" },
    { "paired with another SDK token, pair again to use this one",
      "已用另一个 SDK 令牌配对，要用这个需重新配对" },
    { "Muse app: %s\n%s", "Muse 应用：%s\n%s" },
    { "Starting", "启动中" },
    { "Ready to pair", "可配对" },
    { "App connected", "应用已连接" },
    { "Confirm pairing", "确认配对" },
    { "Online", "在线" },
    { "Error", "错误" },
    { "Not allowed", "不允许" },
    { "Not saved", "未保存" },
    { "Set here", "在此设置" },
    { "Set", "已设置" },
    { "Set, %u chars\n%s", "已设置，%u 字符\n%s" },
    { "Set, %u chars", "已设置，%u 字符" },
    { "Not a token", "不是令牌" },
    { "Pair with the Muse app to use your account; a device token here overrides it, and a long one is easier to send over Bluetooth. The VM ID picks one of your VMs. The SDK token is from gadgets.muse.ai; one set here replaces the firmware's. It shows as its length and the start of its SHA-256, never any of it. Reset pairing is on the Bluetooth page.",
      "用 Muse 应用配对使用你的账号；这里的设备令牌优先，长令牌用蓝牙发更方便。VM ID 选你的虚拟机。SDK 令牌来自 gadgets.muse.ai，在此设置会替换固件里的。只显示长度和 SHA-256 开头，不显示内容。重置配对在蓝牙页。" },
    /* About / battery / developer */
    { "Model", "型号" },
    { "FW", "固件" },
    { "ID", "ID" },
    { "Last reset", "上次重启" },
    { "Used", "已用" },
    { "A full charge", "满电" },
    { "Chip asleep", "芯片休眠" },
    { "Wakes", "唤醒次数" },
    { "CPU busy", "CPU 忙碌" },
    { "Start over", "重新开始" },
    { "No battery", "无电池" },
    { "Unplug USB to start measuring.", "拔掉 USB 开始计量。" },
    { "On battery for %s", "用电池已 %s" },
    { "Last run: %s on battery", "上次：用电池 %s" },
    { "lasts ~%d h", "约可用 %d 小时" },
    { "%d%% so far", "已用 %d%%" },
    { "measuring", "计量中" },
    { "Also kept awake by: %s", "还被唤醒于：%s" },
    { "Unplug first", "先拔掉" },
    { "%d h %d min", "%d 小时 %d 分钟" },
    { "%d min", "%d 分钟" },
    { "Measures from unplugging USB until it's plugged back in. The gauge moves in 1% steps, so give it a few hours. Chip asleep is time in light sleep; CPU busy is time a core was running a task.",
      "从拔掉 USB 到再插上计量。电量按 1% 跳，给它几小时。芯片休眠是浅睡时间，CPU 忙碌是核心跑任务的时间。" },
    { "Power on", "开机" },
    { "Crash", "崩溃" },
    { "Watchdog", "看门狗" },
    { "Wake from sleep", "休眠唤醒" },
    { "Low voltage", "低电压" },
    { "USB", "USB" },
    { "Other", "其他" },
    { "Developer mode", "开发者模式" },
    { "Free memory", "空闲内存" },
    { "Up", "运行" },
    { "Tests", "测试" },
    { "2 tests", "2 项测试" },
    { "Vibration", "震动" },
    { "Muse image", "Muse 图片" },
    { "Test tone", "测试音" },
    { "Bench tools: the USB console (>status, >face=, >call, >vib=) and tools/muse/snap.py.",
      "调试工具：USB 控制台（>status、>face=、>call、>vib=）和 tools/muse/snap.py。" },
    { "Muse Gadgets. Developer mode is on.", "Muse Gadgets。开发者模式已开。" },
    { "Muse Gadgets. Tap FW five times for developer mode.",
      "Muse Gadgets。点固件五次开开发者模式。" },
    { "Developer mode on", "开发者模式已开" },
    { "%d more tap%s for developer mode", "再点 %d 次开开发者模式" },
    /* Text entry */
    { "Show", "显示" },
    { "Hide", "隐藏" },
    /* Appearance / avatar (when built) */
    { "Automatic", "自动" },
    { "Dark", "深色" },
    { "Light", "浅色" },
    { "Theme", "主题" },
    { "APPEARANCE", "外观" },
    { "AVATAR", "头像" },
    { "My Muse", "我的 Muse" },
    { "Built-in", "内置" },
    { "Source", "来源" },
    { "Status", "状态" },
    { "Refresh now", "立即刷新" },
    { "Clear saved avatar", "清除已保存头像" },
    { "Ask Muse for an image", "向 Muse 要图片" },
    { "Automatic follows the content background when available.",
      "自动跟随内容背景（有的话）。" },
    { "Could not save appearance", "外观没保存上" },
    /* 1.20 (ning: 设置里还有英文): the rows/values/notes added since
     * v25 that had no entry and fell back to English, plus the status
     * detail lines muse_settings_ui.c now looks up with T(). */
    { "Double-tap wakes the screen while plugged in or while the screen clock shows. On battery the dark screen sleeps deeply; a button or a push wakes it.",
      "插电时或表盘亮着时，双击可亮屏。电池供电时黑屏深度休眠，按键或推送唤醒。" },
    { "Run apps", "运行应用" },
    { "Apps", "应用" },
    { "Phone camera", "手机相机" },
    { "SD card", "SD 卡" },
    { "End %d:%02d", "结束 %d:%02d" },
    { "This software uses the CJK font font.",
      "本软件使用 CJK font 字体。This software uses the CJK font font." },
    { "%d h %02d min", "%d 小时 %02d 分钟" },
    { "Pair in the Muse app", "在 Muse 应用里配对" },
    { "Waiting for Wi-Fi", "等待 Wi-Fi" },
    { "Connects when you talk", "说话时连接" },
    { "Through Home Link, text replies", "经 Home Link，文字回复" },
    { "Connecting...", "连接中..." },
    { "Joining...", "加入中..." },
    { "No saved network nearby", "附近没有已保存网络" },
    { "Can't join; retrying", "加入失败，重试中" },
    { "Starting...", "启动中..." },
    { "Can't ask: %s.", "不能问：%s。" },
    { "not on this gadget", "这台设备不支持" },
    { "already asking", "已经在问了" },
    { "No tests on this board.", "这块板没有测试。" },
    { "Cancel", "取消" },
    { "Empty", "空" },
    { "Pulses", "脉冲" },
    { "Presets", "预设" },
    { "Tap", "轻震" },
    { "Double", "双震" },
    { "Long", "长震" },
    { "Ring", "响铃震" },
    { "Success", "成功" },
    { "ERM, on/off", "ERM，开关" },
    { "ERM, strength", "ERM，强度" },
    { "LRA, on/off", "LRA，开关" },
    { "LRA, strength", "LRA，强度" },
    { "Shortest pulse %u ms", "最短脉冲 %u ms" },
    { "lengthened to %u ms", "延长到 %u ms" },
    { "up to %u s", "至多 %u 秒" },
    { "Strength (this test's only; never saved)", "强度（仅本次测试，不保存）" },
    { "Stop", "停止" },
    { "Any key stops it too. Tests skip the Vibration switch, never the safety limits.",
      "按任意键也可停止。测试跳过震动开关，但不跳过安全限制。" },
    { "tap to stop", "点按停止" },
    { "Test pulses and presets through the haptics engine, with its safety limits.",
      "通过震动引擎测试脉冲和预设，带安全限制。" },
};

static const char *zh_menu_lookup(const char *en)
{
    for (size_t i = 0; i < sizeof(ZH_MENU) / sizeof(ZH_MENU[0]); i++) {
        if (!strcmp(ZH_MENU[i].en, en)) {
            return ZH_MENU[i].text;
        }
    }
    return zh_lookup(en);   /* call/caption words shared with ZH */
}
#endif

#if CONFIG_MUSE_UI_LANG_VI || CONFIG_MUSE_UI_LANG_PT_BR
#if CONFIG_MUSE_UI_LANG_VI
/* Short names, in sentence case like the English: they head the
 * screen. A turn's listening, thinking and speaking show no name.
 * READY: muse_ui.c sizes the state row with it. */
static const muse_lang_entry_t STATUS[] = {
    { "Waking up", "Đang khởi động" },
    { "READY", "SẴN SÀNG" },
    { "Ready", "Sẵn sàng" },
    { "Error", "Lỗi" },
    { "Goodbye", "Tạm biệt" },
    { "Wi-Fi off", "Wi-Fi đang tắt" },
    { "Set up Wi-Fi", "Chưa cài Wi-Fi" },
    { "No Wi-Fi", "Không có Wi-Fi" },
    { "Reconnecting", "Đang kết nối lại" },
    { "Connecting", "Đang kết nối" },
    { "Can't reach Muse", "Không kết nối được" },
    { "USB power", "Nguồn USB" },
    { "Charging %d%%", "Đang sạc %d%%" },
    { "Battery %d%%", "Pin %d%%" },
};

/* Sentence case: a capital with two marks (Ấ, Ễ) is cramped in 16 px. */
static const muse_lang_entry_t MESSAGES[] = {
    /* The voice path (muse_voice.c, muse_app.c) */
    { "Waking up...", "Đang khởi động..." },
    { "Recording...", "Đang ghi âm..." },
    { "Recording %.1fs", "Đang ghi âm %.1fs" },
    { "Sending voice note", "Đang gửi tin nhắn thoại" },
    { "Note sent, waiting for Muse", "Đã gửi, đang chờ Muse" },
    { "Hold to talk", "Giữ nút lâu hơn để nói" },   /* a press too short to count */
    { "Record a longer note", "Hãy ghi âm lâu hơn" },
    { "Microphone error, try again", "Lỗi mic - thử lại" },
    { "Set up Muse first", "Hãy cài đặt Muse trước" },
    { "Not now", "Để sau" },   /* a re-setup's prompt dismissed */
    { "No Wi-Fi", "Không có Wi-Fi" },
    { "Can't reach Muse", "Không kết nối được Muse" },
    { "Didn't catch that", "Chưa nghe rõ, nói lại nhé" },
    { "Audio didn't start", "Lỗi khởi động âm thanh" },
    /* Notes saved to send later */
    { "Couldn't save the note", "Không lưu được tin nhắn" },
    { "Saved, will try again", "Đã lưu, sẽ thử lại" },
    { "Saved, sends when online", "Đã lưu, sẽ gửi khi có mạng" },
    { "Sending saved note", "Đang gửi tin nhắn đã lưu" },
    { "Saved note sent", "Đã gửi tin nhắn đã lưu" },
    { "COULDN'T SEND A SAVED NOTE", "Không gửi được tin nhắn đã lưu" },
    { "Saved note: will try again", "Tin nhắn đã lưu: sẽ thử lại" },
    { "Notes still waiting to send", "Còn tin nhắn chờ gửi" },
    { "MAY HAVE SENT - SEE MUSE APP", "Có thể đã gửi: xem app Muse" },
    /* A turn that failed (Muse's own errors, muse_chat*.c) */
    { "CAN'T REACH MUSE", "Không kết nối được Muse" },
    { "MUSE NOT SET UP", "Chưa cài đặt Muse" },
    { "LOST CONNECTION TO MUSE", "Mất kết nối với Muse" },
    { "NO REPLY FROM MUSE", "Muse chưa trả lời" },
    { "DIDN'T CATCH THAT", "Chưa nghe rõ, nói lại nhé" },
    { "MUSE STOPPED LISTENING", "Muse đã ngừng nghe" },
    { "MUSE COULDN'T LISTEN", "Muse không nghe được" },
    { "MUSE DIDN'T TAKE IT", "Muse không nhận tin nhắn" },
    { "INTERRUPTED", "Đã bị ngắt" },
    { "CANCELLED", "Đã huỷ" },
    { "SETTINGS CHANGED", "Đã đổi cài đặt" },
    { "REPLY TOO LONG", "Câu trả lời quá dài" },
    { "REPLY TOO LONG: SEE MUSE APP", "Trả lời quá dài: xem app Muse" },
    { "REPLY BUFFER LIMIT - TRY AGAIN", "Bộ nhớ đệm đầy, thử lại nhé" },
    { "MUSE REPLY ACCESS DENIED (403)", "Muse từ chối truy cập (403)" },
    { "MUSE REPLY AUTH REQUIRED (401)", "Muse cần đăng nhập lại (401)" },
    { "CAN'T SUBSCRIBE TO MUSE", "Không nhận được tin từ Muse" },
    { "CAN'T KEEP UP", "Xử lý không kịp" },
    { "OUT OF MEMORY", "Hết bộ nhớ" },
    /* Buttons and power */
    { "Speaker on", "Đã bật loa" },
    { "Speaker off", "Đã tắt loa" },
    { "Hold to mute", "Giữ để tắt tiếng" },
    { "Hold to unmute", "Giữ để bật tiếng" },
    { "Hold to power off", "Giữ để tắt máy" },
    { "Goodbye!", "Tạm biệt!" },
    { "Couldn't power off", "Không tắt được máy" },
    { "Phone setup on", "Đã bật cài đặt qua điện thoại" },
    { "Phone setup: %s", "Cài qua ĐT: %s" },
    { "Phone setup off", "Đã tắt cài đặt qua điện thoại" },
    { "Resetting...", "Đang đặt lại..." },
    { "RESTARTING...", "Đang khởi động lại..." },
};

/* The button menu (muse_menu.c) and the pairing card (muse_ui.c): sentence
 * case, in Montserrat, but for the titles and pages, drawn in unscii, whose
 * accented letters come from the caption font. */
static const muse_lang_entry_t MENU[] = {
    /* Rows */
    { "Volume", "Âm lượng" },
    { "Speaker", "Loa" },
    { "Brightness", "Độ sáng" },
    { "Mic gain", "Độ nhạy mic" },
    { "Auto-sleep", "Tự ngủ" },
    { "Text size", "Cỡ chữ" },
    { "Phone setup", "Cài qua điện thoại" },
    { "Status", "Trạng thái" },
    { "Battery", "Pin" },
    { "Reset pairing", "Đặt lại ghép nối" },
    { "Screen off", "Tắt màn hình" },
    { "Power off", "Tắt máy" },
    { "Close menu", "Đóng menu" },
    /* What the talk button does */
    { "Change", "Đổi" },
    { "Toggle", "Bật/tắt" },
    { "Open", "Mở" },
    { "Select", "Chọn" },
    { "Close", "Đóng" },
    { "Back", "Quay lại" },
    { "Reset", "Đặt lại" },
    { "Cancel", "Huỷ" },
    { "Esc Back", "Esc Quay lại" },
    { "Esc Cancel", "Esc Huỷ" },
    { LV_SYMBOL_DOWN " Down", LV_SYMBOL_DOWN " Xuống" },
    { "Down " LV_SYMBOL_RIGHT, "Xuống " LV_SYMBOL_RIGHT },
    /* Values */
    { "On", "Bật" },
    { "Off", "Tắt" },
    { "Not set", "Chưa cài" },
    { "Joining", "Đang vào" },
    { "Failed", "Lỗi" },
    { "Not found", "Không thấy" },
    { "Never", "Không bao giờ" },
    { "30 s", "30 giây" },
    { "1 min", "1 phút" },
    { "2 min", "2 phút" },
    { "5 min", "5 phút" },
    { "10 min", "10 phút" },
    { "Small", "Nhỏ" },
    { "Medium", "Vừa" },
    { "Large", "Lớn" },
    { "Extra small", "Rất nhỏ" },
    { "Extra large", "Rất lớn" },
    { "Custom", "Tuỳ chỉnh" },
    /* Titles: the menu's, upper case; the others are their rows' names above */
    { "MENU", "CÀI ĐẶT" },
    { "MENU  ^v Move  <> Change", "CÀI ĐẶT  ^v Chọn  <> Đổi" },
    /* Pages, their columns lined up as in the English */
    { "Wi-Fi %s\nIP    %s\nLink  %s\nMuse  %s\nPhone %s\nPower %s\nVer   %s",
      "Wi-Fi %s\nIP    %s\nLink  %s\nMuse  %s\nĐT    %s\nNguồn %s\nBản   %s" },
    { "off", "tắt" },
    { "offline", "mất mạng" },
    { "Connected", "Đã kết nối" },
    { "Starting", "Đang khởi động" },
    { "Ready to pair", "Chờ ghép nối" },
    { "App connected", "App đã kết nối" },
    { "Confirm pairing", "Xác nhận ghép nối" },
    { "Connecting", "Đang kết nối" },
    { "Online", "Trực tuyến" },
    { "Offline", "Ngoại tuyến" },
    { "Error", "Lỗi" },
    { "Not set up", "Chưa cài" },
    { "Saved", "Đã lưu" },
    { "Can't connect", "Không kết nối được" },
    { "Unplug USB to\nmeasure how\nlong the\nbattery lasts.", "Rút USB để\nđo xem pin\ndùng được\nbao lâu." },
    { "%s %s\nBatt  %d>%d%%\nRate  %s\nFull  %s\nOff   %s\nSleep %s\nWakes %s\nBusy  %s",
      "%s %s\nPin   %d>%d%%\nHao   %s\nĐầy   %s\nTắt   %s\nNgủ   %s\nThức  %s\nBận   %s" },
    { "On batt", "Dùng pin" },
    { "Last run", "Lần trước" },
    { "Turn Muse off?\n\nPress the %s button to turn it back on.", "Tắt Muse?\n\nBấm nút %s để bật lại." },
    { "Forget Wi-Fi and the Muse app pairing, then restart?", "Quên Wi-Fi và ghép nối app Muse, rồi khởi động lại?" },
    /* The pairing card */
    { "Pairing code", "Mã ghép nối" },
    { "Enter on phone", "Nhập trên điện thoại" },
    { "Enter it on your phone", "Nhập mã trên điện thoại" },
    { "Press", "Bấm" },
    { "Press button", "Bấm nút" },
    { "%s button", "Nút %s" },
    { "Press the %s button", "Bấm nút %s" },
    { "Muse app", "App Muse" },
    { "Pair with Muse", "Ghép nối với Muse" },
    { "Confirm", "Xác nhận" },
    { "Tap Confirm to pair", "Chạm Xác nhận để ghép nối" },
};

#elif CONFIG_MUSE_UI_LANG_PT_BR
/* Short names, in sentence case like the English (READY: muse_ui.c sizes
 * the state row with it): they head the screen. No accents, so the unscii
 * status font draws them as it is. */
static const muse_lang_entry_t STATUS[] = {
    { "Waking up", "Iniciando" },
    { "READY", "PRONTO" },
    { "Ready", "Pronto" },
    { "Error", "Erro" },
    { "Goodbye", "Tchau" },
    { "Wi-Fi off", "Wi-Fi desligado" },
    { "Set up Wi-Fi", "Configure o Wi-Fi" },
    { "No Wi-Fi", "Sem Wi-Fi" },
    { "Reconnecting", "Reconectando" },
    { "Connecting", "Conectando" },
    { "Can't reach Muse", "Sem conexao" },
    { "USB power", "Energia USB" },
    { "Charging %d%%", "Carregando %d%%" },
    { "Battery %d%%", "Bateria %d%%" },
};

/* Upper case like the English; accented capitals come from the caption
 * font (CONFIG_MUSE_LATIN_FONT). */
static const muse_lang_entry_t MESSAGES[] = {
    /* The voice path */
    { "Waking up...", "INICIANDO..." },
    { "LISTENING...", "OUVINDO..." },
    { "Recording...", "GRAVANDO..." },
    { "LISTENING %.1fs", "OUVINDO %.1fs" },
    { "Recording %.1fs", "GRAVANDO %.1fs" },
    { "Sending voice note", "ENVIANDO ÁUDIO" },
    { "Note sent, waiting for Muse", "ENVIADO - AGUARDANDO O MUSE" },
    { "Hold to talk", "SEGURE MAIS PARA FALAR" },
    { "Record a longer note", "GRAVE UM ÁUDIO MAIS LONGO" },
    { "Microphone error, try again", "ERRO NO MICROFONE - TENTE DE NOVO" },
    { "SET UP MUSE FIRST", "CONFIGURE O MUSE PRIMEIRO" },
    { "Set up Muse first", "CONFIGURE O MUSE PRIMEIRO" },
    { "Not now", "AGORA NÃO" },
    { "No Wi-Fi", "SEM WI-FI" },
    { "Audio didn't start", "FALHA AO INICIAR O ÁUDIO" },
    { "Muse has an answer", "O MUSE TEM UMA RESPOSTA" },
    { "No reply yet", "AINDA SEM RESPOSTA" },
    { "One moment...", "UM MOMENTO..." },
    { "Input lost, press again", "ENTRADA PERDIDA - APERTE DE NOVO" },
    { "Mic buffer full, release and retry", "MIC CHEIO - SOLTE E TENTE DE NOVO" },
    { "Reply missed, hold to try again", "RESPOSTA PERDIDA - SEGURE E REPITA" },
    /* Notes saved to send later */
    { "Couldn't save the note", "NÃO DEU PARA SALVAR O ÁUDIO" },
    { "Saved, will try again", "SALVO, VOU TENTAR DE NOVO" },
    { "Saved, sends when online", "SALVO, ENVIA QUANDO TIVER REDE" },
    { "Sending saved note", "ENVIANDO ÁUDIO SALVO" },
    { "Saved note sent", "ÁUDIO SALVO ENVIADO" },
    { "COULDN'T SEND A SAVED NOTE", "NÃO DEU PARA ENVIAR O ÁUDIO SALVO" },
    { "Saved note: will try again", "ÁUDIO SALVO: VOU TENTAR DE NOVO" },
    { "Notes still waiting to send", "ÁUDIOS AINDA AGUARDANDO ENVIO" },
    { "MAY HAVE SENT - SEE MUSE APP", "PODE TER SIDO ENVIADO: VEJA NO APP" },
    /* A turn that failed */
    { "CAN'T REACH MUSE", "SEM CONEXÃO COM O MUSE" },
    { "Can't reach Muse", "SEM CONEXÃO COM O MUSE" },
    { "MUSE NOT SET UP", "MUSE NÃO CONFIGURADO" },
    { "LOST CONNECTION TO MUSE", "CONEXÃO COM O MUSE PERDIDA" },
    { "NO REPLY FROM MUSE", "O MUSE NÃO RESPONDEU" },
    { "DIDN'T CATCH THAT", "NÃO ENTENDI, FALE DE NOVO" },
    { "Didn't catch that", "NÃO ENTENDI, FALE DE NOVO" },
    { "MUSE STOPPED LISTENING", "O MUSE PAROU DE OUVIR" },
    { "MUSE COULDN'T LISTEN", "O MUSE NÃO CONSEGUIU OUVIR" },
    { "MUSE DIDN'T TAKE IT", "O MUSE NÃO RECEBEU" },
    { "INTERRUPTED", "INTERROMPIDO" },
    { "CANCELLED", "CANCELADO" },
    { "SETTINGS CHANGED", "CONFIGURAÇÕES ALTERADAS" },
    { "REPLY TOO LONG", "RESPOSTA LONGA DEMAIS" },
    { "REPLY TOO LONG: SEE MUSE APP", "RESPOSTA LONGA: VEJA NO APP" },
    { "REPLY BUFFER LIMIT - TRY AGAIN", "LIMITE DE RESPOSTA - TENTE DE NOVO" },
    { "MUSE REPLY ACCESS DENIED (403)", "ACESSO NEGADO PELO MUSE (403)" },
    { "MUSE REPLY AUTH REQUIRED (401)", "O MUSE PEDIU LOGIN (401)" },
    { "CAN'T SUBSCRIBE TO MUSE", "SEM RECEBER MENSAGENS DO MUSE" },
    { "CAN'T KEEP UP", "NÃO ESTOU DANDO CONTA" },
    { "OUT OF MEMORY", "SEM MEMÓRIA" },
    /* Live calls */
    { "Connecting to Muse...", "CONECTANDO AO MUSE..." },
    { "Hanging up...", "DESLIGANDO..." },
    { "Hold yellow to talk", "SEGURE O AMARELO PARA FALAR" },
    { "In a call, press to hang up", "EM CHAMADA - APERTE P/ DESLIGAR" },
    /* Buttons and power */
    { "Speaker on", "ALTO-FALANTE LIGADO" },
    { "Speaker off", "ALTO-FALANTE DESLIGADO" },
    { "Hold to mute", "SEGURE PARA SILENCIAR" },
    { "Hold to unmute", "SEGURE PARA ATIVAR O SOM" },
    { "Hold to power off", "SEGURE PARA DESLIGAR" },
    { "Goodbye!", "TCHAU!" },
    { "Couldn't power off", "NÃO DEU PARA DESLIGAR" },
    { "Phone setup on", "CONFIG. PELO CELULAR LIGADA" },
    { "Phone setup: %s", "CONFIG. CELULAR: %s" },
    { "Phone setup off", "CONFIG. PELO CELULAR DESLIGADA" },
    { "Resetting...", "REDEFININDO..." },
    { "RESTARTING...", "REINICIANDO..." },
};

/* The button menu (muse_menu.c), the pairing card (muse_ui.c), the latest
 * reply page and the touch settings pages: sentence case, in Montserrat
 * with its Portuguese letters (fonts/muse_font_pt_<px>.c). */
static const muse_lang_entry_t MENU[] = {
    /* Rows */
    { "Volume", "Volume" },
    { "Speaker", "Alto-falante" },
    { "Brightness", "Brilho" },
    { "Mic gain", "Ganho do mic" },
    { "Auto-sleep", "Repouso automático" },
    { "Text size", "Tamanho do texto" },
    { "Phone setup", "Config. pelo celular" },
    { "Status", "Status" },
    { "Battery", "Bateria" },
    { "Reset pairing", "Refazer pareamento" },
    { "Screen off", "Apagar a tela" },
    { "Power off", "Desligar" },
    { "Close menu", "Fechar menu" },
    /* What the talk button does */
    { "Change", "Mudar" },
    { "Toggle", "Alternar" },
    { "Open", "Abrir" },
    { "Select", "Escolher" },
    { "Close", "Fechar" },
    { "Back", "Voltar" },
    { "Reset", "Redefinir" },
    { "Cancel", "Cancelar" },
    { "Esc Back", "Esc Voltar" },
    { "Esc Cancel", "Esc Cancelar" },
    { LV_SYMBOL_DOWN " Down", LV_SYMBOL_DOWN " Descer" },
    { "Down " LV_SYMBOL_RIGHT, "Descer " LV_SYMBOL_RIGHT },
    /* Values */
    { "On", "Ligado" },
    { "Off", "Desligado" },
    { "Not set", "Não definido" },
    { "Joining", "Entrando" },
    { "Failed", "Falhou" },
    { "Not found", "Não encontrada" },
    { "Never", "Nunca" },
    { "30 s", "30 s" },
    { "1 min", "1 min" },
    { "2 min", "2 min" },
    { "5 min", "5 min" },
    { "10 min", "10 min" },
    { "Small", "Pequeno" },
    { "Medium", "Médio" },
    { "Large", "Grande" },
    { "Extra small", "Muito pequeno" },
    { "Extra large", "Muito grande" },
    { "Custom", "Personalizado" },
    /* Titles: the menu's, upper case; the others are their rows' names above */
    { "MENU", "MENU" },
    { "MENU  ^v Move  <> Change", "MENU  ^v Mover  <> Mudar" },
    /* Pages, their columns lined up as in the English */
    { "Wi-Fi %s\nIP    %s\nLink  %s\nMuse  %s\nPhone %s\nPower %s\nVer   %s", "Wi-Fi %s\nIP    %s\nLink  %s\nMuse  %s\nCel   %s\nEnerg %s\nVer   %s" },
    { "off", "desl." },
    { "offline", "offline" },
    { "Connected", "Conectado" },
    { "Starting", "Iniciando" },
    { "Ready to pair", "Pronto para parear" },
    { "App connected", "App conectado" },
    { "Confirm pairing", "Confirme o pareamento" },
    { "Connecting", "Conectando" },
    { "Online", "Online" },
    { "Offline", "Offline" },
    { "Error", "Erro" },
    { "Not set up", "Não configurado" },
    { "Saved", "Salvo" },
    { "Can't connect", "Sem conexão" },
    { "Unplug USB to\nmeasure how\nlong the\nbattery lasts.", "Tire o USB\npara medir\nquanto a\nbateria dura." },
    { "%s %s\nBatt  %d>%d%%\nRate  %s\nFull  %s\nOff   %s\nSleep %s\nWakes %s\nBusy  %s", "%s %s\nBat   %d>%d%%\nTaxa  %s\nCheia %s\nApag  %s\nSono  %s\nAcord %s\nOcup  %s" },
    { "On batt", "Na bateria" },
    { "Last run", "Última" },
    { "Turn Muse off?\n\nPress the %s button to turn it back on.", "Desligar o Muse?\n\nAperte o botão %s para religar." },
    { "Forget Wi-Fi and the Muse app pairing, then restart?", "Esquecer o Wi-Fi e o pareamento do app Muse e reiniciar?" },
    /* The pairing card */
    { "Pairing code", "Código de pareamento" },
    { "Enter on phone", "Digite no celular" },
    { "Enter it on your phone", "Digite no seu celular" },
    { "Press", "Aperte" },
    { "Press button", "Aperte o botão" },
    { "%s button", "Botão %s" },
    { "Press the %s button", "Aperte o botão %s" },
    { "Muse app", "App Muse" },
    { "Pair with Muse", "Parear com o app Muse" },
    { "Confirm", "Confirmar" },
    { "Tap Confirm to pair", "Toque em Confirmar" },
    /* The latest reply page (muse_latest_reply.c) */
    { "LATEST REPLY", "ÚLTIMA RESPOSTA" },
    { "No reply yet", "Ainda sem resposta" },
    { "New reply", "Nova resposta" },
    { "Latest reply unavailable", "Última resposta indisponível" },
    /* The touch settings pages (muse_settings_ui.c) */
    { "Settings", "CONFIGURAÇÕES" },
    { "Run apps", "Rodar apps" },
    { "Apps", "Apps" },
    { "Muse", "Muse" },
    { "Bluetooth", "Bluetooth" },
    { "Screen", "Tela" },
    { "Sound", "Som" },
    { "Sleep", "Repouso" },
    { "Phone camera", "Câmera do celular" },
    { "Not nearby", "Fora de alcance" },
    { "Mic only", "Só microfone" },
    { "No audio", "Sem áudio" },
    { "Muted", "Mudo" },
    { "Ready", "Pronto" },
    { "No phone", "Sem celular" },
    { "30 seconds", "30 segundos" },
    { "1 minute", "1 minuto" },
    { "2 minutes", "2 minutos" },
    { "5 minutes", "5 minutos" },
    { "Show", "Mostrar" },
    { "Hide", "Ocultar" },
    { "Password", "Senha" },
    { "Empty if it's open", "Vazio se for aberta" },
    { "Other network", "Outra rede" },
    { "Network name", "Nome da rede" },
    { "Saved networks", "Redes salvas" },
    { "Tap to forget", "Toque para esquecer" },
    { "Hidden", "Oculta" },
    { "saved", "salva" },
    { "secured", "protegida" },
    { "open", "aberta" },
    { "saved  ", "salva  " },
    { "open  ", "aberta  " },
    { "No networks found", "Nenhuma rede encontrada" },
    { "WI-FI", "WI-FI" },
    { LV_SYMBOL_REFRESH "  Scan for networks", LV_SYMBOL_REFRESH "  Procurar redes" },
    { "Other network...", "Outra rede..." },
    { "MAC address", "Endereço MAC" },
    { "Muse remembers up to 8 networks and joins the strongest one in range. Tap a saved one twice to forget it.", "O Muse lembra até 8 redes e entra na de sinal mais forte. Toque duas vezes numa rede salva para esquecê-la." },
    { "Wi-Fi is off", "Wi-Fi desligado" },
    { "No saved networks. Scan and pick one.", "Nenhuma rede salva. Procure e escolha uma." },
    { "Joining %s\n%s", "Entrando em %s\n%s" },
    { "Connected to %s\n%s", "Conectado a %s\n%s" },
    { "Connected to %s\n%s  -  %d dBm", "Conectado a %s\n%s  -  %d dBm" },
    { "No saved network nearby\nLooking again within a minute", "Nenhuma rede salva por perto\nProcurando de novo em até 1 minuto" },
    { "Couldn't join %s\n%s", "Não deu para entrar em %s\n%s" },
    { "Scanning...", "Procurando..." },
    { "PROXY", "PROXY" },
    { "Configure Proxy", "Configurar proxy" },
    { "Port", "Porta" },
    { "Username", "Usuário" },
    { "Save", "Salvar" },
    { "Proxy server", "Servidor proxy" },
    { "Host name or IP", "Nome do host ou IP" },
    { "Proxy port", "Porta do proxy" },
    { "Proxy username", "Usuário do proxy" },
    { "Proxy password", "Senha do proxy" },
    { "Invalid; select mode", "Inválido; escolha o modo" },
    { "Check server, port and authentication", "Confira servidor, porta e autenticação" },
    { "Saving...", "Salvando..." },
    { "Save failed; try again", "Não deu para salvar; tente de novo" },
    { "Busy or network forgotten; try again", "Ocupado ou rede esquecida; tente de novo" },
    { "Cloud connections use this network's proxy. Local traffic stays direct.", "As conexões com a nuvem usam o proxy desta rede. O tráfego local continua direto." },
    { "SDK token", "Token do SDK" },
    { "Empty keeps the current one; a new one restarts", "Vazio mantém o atual; um novo reinicia" },
    { "Muse server", "Servidor do Muse" },
    { "Empty for the default", "Vazio para o padrão" },
    { "VM ID", "ID da VM" },
    { "Optional", "Opcional" },
    { "Device token", "Token do aparelho" },
    { "Empty keeps the current one", "Vazio mantém o atual" },
    { "Resetting...", "Redefinindo..." },
    { "Tap again to reset", "Toque de novo para redefinir" },
    { "MUSE", "MUSE" },
    { "Server", "Servidor" },
    { "Test connection", "Testar conexão" },
    { "not paired", "não pareado" },
    { "paired", "pareado" },
    { "paired with another SDK token, pair again to use this one", "pareado com outro token do SDK; pareie de novo para usar este" },
    { "Muse app: %s\n%s", "App Muse: %s\n%s" },
    { "Set here", "Definido aqui" },
    { "Set", "Definido" },
    { "Not a token", "Não é um token" },
    { "Not allowed", "Não permitido" },
    { "Not saved", "Não salvo" },
    { "Forget paired phones", "Esquecer celulares pareados" },
    { "Visible as %s", "Visível como %s" },
    { "Phone connected\n%s", "Celular conectado\n%s" },
    { "Paired", "Pareado" },
    { "Waiting for pairing", "Aguardando pareamento" },
    { "Voice notes", "Mensagens de voz" },
    { "Off: hold yellow to talk live, release to listen; blue ends the call. On: hold yellow to send a voice note. Applies to the next call.", "Desligado: segure o amarelo para falar ao vivo, solte para ouvir; o azul encerra a chamada. Ligado: segure o amarelo para mandar uma mensagem de voz. Vale a partir da próxima chamada." },
    { "Mic level", "Nível do mic" },
    { "Talk at arm's length: the bar should reach green (-30 to -15 dBFS) without going orange.", "Fale a um braço de distância: a barra deve chegar ao verde (-30 a -15 dBFS) sem passar para o laranja." },
    { LV_SYMBOL_EYE_CLOSE "  Sleep now", LV_SYMBOL_EYE_CLOSE "  Apagar agora" },
    { "Used", "Usado" },
    { "A full charge", "Carga completa" },
    { "Chip asleep", "Chip dormindo" },
    { "Wakes", "Despertares" },
    { "CPU busy", "CPU ocupada" },
    { LV_SYMBOL_REFRESH "  Start over", LV_SYMBOL_REFRESH "  Recomeçar" },
    { "Measures from unplugging USB until it's plugged back in. The gauge moves in 1% steps, so give it a few hours. Chip asleep is time in light sleep; CPU busy is time a core was running a task.", "Mede do momento em que o USB sai até ele voltar. O medidor anda de 1% sem frações, então espere algumas horas. Chip dormindo é o tempo em sono leve; CPU ocupada é o tempo em que um núcleo executou uma tarefa." },
    { "%d h %d min", "%d h %d min" },
    { "%d min", "%d min" },
    { "No battery", "Sem bateria" },
    { "Unplug USB to start measuring.", "Tire o USB para começar a medir." },
    { "On battery for %s", "Na bateria há %s" },
    { "Last run: %s on battery", "Última vez: %s na bateria" },
    { "None", "Nada" },
    { "lasts ~%d h", "dura ~%d h" },
    { "measuring", "medindo" },
    { "%d%% so far", "%d%% até agora" },
    { "Also kept awake by: %s", "Também acordado por: %s" },
    { LV_SYMBOL_POWER "  Power off", LV_SYMBOL_POWER "  Desligar" },
    { "Restart", "Reiniciar" },
};
#endif /* language tables */

static const char *lookup(const muse_lang_entry_t *t, size_t n, const char *en)
{
    for (size_t i = 0; i < n; i++) {
        if (!strcmp(t[i].en, en)) {
            return t[i].text;
        }
    }
    return en;
}

const char *muse_lang_status(const char *en)
{
    return lookup(STATUS, sizeof(STATUS) / sizeof(STATUS[0]), en);
}

const char *muse_lang_message(const char *en)
{
    return lookup(MESSAGES, sizeof(MESSAGES) / sizeof(MESSAGES[0]), en);
}

const char *muse_lang_menu(const char *en)
{
    return lookup(MENU, sizeof(MENU) / sizeof(MENU[0]), en);
}

/* LVGL's Montserrat has ASCII and its symbols; fonts/muse_font_vi_<px>.c has
 * Montserrat's Vietnamese letters at the same size and baseline, and
 * fonts/muse_font_pt_<px>.c its Portuguese ones (with 16 px for the touch
 * settings pages). */
#if CONFIG_MUSE_UI_LANG_VI
#define LANG_FONT(px) muse_font_vi_##px
#else
#define LANG_FONT(px) muse_font_pt_##px
#define LANG_FONT_16 1
#endif
#if LV_FONT_MONTSERRAT_12
LV_FONT_DECLARE(LANG_FONT(12))
#endif
LV_FONT_DECLARE(LANG_FONT(14))
#if LANG_FONT_16 && LV_FONT_MONTSERRAT_16
LV_FONT_DECLARE(LANG_FONT(16))
#endif
LV_FONT_DECLARE(LANG_FONT(20))
LV_FONT_DECLARE(LANG_FONT(28))

const lv_font_t *muse_lang_montserrat(const lv_font_t *font)
{
    static const struct {
        const lv_font_t *base, *letters;
    } SIZES[] = {
#if LV_FONT_MONTSERRAT_12
        { &lv_font_montserrat_12, &LANG_FONT(12) },
#endif
        { &lv_font_montserrat_14, &LANG_FONT(14) },
#if LANG_FONT_16 && LV_FONT_MONTSERRAT_16
        { &lv_font_montserrat_16, &LANG_FONT(16) },
#endif
        { &lv_font_montserrat_20, &LANG_FONT(20) },
        { &lv_font_montserrat_28, &LANG_FONT(28) },
    };
    static lv_font_t copies[sizeof(SIZES) / sizeof(SIZES[0])];
    for (size_t i = 0; i < sizeof(SIZES) / sizeof(SIZES[0]); i++) {
        if (font == SIZES[i].base) {
            if (!copies[i].get_glyph_dsc) {
                copies[i] = *font;
                copies[i].fallback = SIZES[i].letters;
            }
            return &copies[i];
        }
    }
    return font;
}
#else
const char *muse_lang_status(const char *en)
{
#if CONFIG_MUSE_BAMBU175
    return zh_lookup(en);
#else
    return en;
#endif
}

const char *muse_lang_message(const char *en)
{
#if CONFIG_MUSE_BAMBU175
    return zh_lookup(en);
#else
    return en;
#endif
}

const char *muse_lang_menu(const char *en)
{
#if CONFIG_MUSE_BAMBU175
    return zh_menu_lookup(en);   /* v25: Settings in Chinese */
#else
    return en;
#endif
}

#if !CONFIG_MUSE_UI_FREEINK
const lv_font_t *muse_lang_montserrat(const lv_font_t *font)
{
    return font;
}
#endif
#endif

#if !CONFIG_MUSE_UI_FREEINK
#if CONFIG_MUSE_LATIN_FONT
LV_FONT_DECLARE(muse_font_latin_16)
#endif

#if CONFIG_MUSE_CJK_FONT_NOTO
LV_FONT_DECLARE(muse_font_cjk_noto_16)
#define LABEL_CJK_FONT muse_font_cjk_noto_16
#elif CONFIG_MUSE_CJK_FONT
LV_FONT_DECLARE(muse_font_cjk_16)
#define LABEL_CJK_FONT muse_font_cjk_16
#endif

const lv_font_t *muse_lang_label_font(const char *text, const lv_font_t *plain)
{
#if CONFIG_MUSE_CJK_FONT
    if (muse_text_has_cjk(text)) {
        /* The CJK font has no ASCII: a copy that falls back to unscii-16,
         * or with CONFIG_MUSE_LATIN_FONT to the accented font (ASCII
         * included), draws a mixed label's other letters too. */
        static lv_font_t cjk_fb;
        if (!cjk_fb.get_glyph_dsc) {
            cjk_fb = LABEL_CJK_FONT;
#if CONFIG_MUSE_LATIN_FONT
            cjk_fb.fallback = &muse_font_latin_16;
#else
            cjk_fb.fallback = &lv_font_unscii_16;
#endif
        }
        return &cjk_fb;
    }
#endif
#if CONFIG_MUSE_LATIN_FONT
    if (muse_text_has_latin(text)) {
        return &muse_font_latin_16;
    }
#endif
    (void)text;
    return plain;
}
#endif

#if CONFIG_MUSE_UI_LANG_PT_BR
/* The letters fonts/muse_font_pt_<px>.c and the caption font have. */
static bool pt_letter(uint32_t c)
{
    static const char LETTERS[] = "ÀÁÂÃÇÉÊÍÓÔÕÚÜàáâãçéêíóôõúü";
    const unsigned char *p = (const unsigned char *)LETTERS;
    while (*p) {
        uint32_t l = ((uint32_t)(p[0] & 0x1F) << 6) | (p[1] & 0x3F);
        if (l == c) {
            return true;
        }
        p += 2;
    }
    return false;
}
#endif

bool muse_lang_showable(const char *text)
{
#if CONFIG_MUSE_UI_LANG_PT_BR
    bool accented = false;
    for (const unsigned char *p = (const unsigned char *)text; *p;) {
        if (*p < 0x80) {
            p++;
        } else if ((p[0] & 0xE0) == 0xC0 && (p[1] & 0xC0) == 0x80
                   && pt_letter(((uint32_t)(p[0] & 0x1F) << 6) | (p[1] & 0x3F))) {
            accented = true;
            p += 2;
        } else {
            return false;   /* anything else is folded to ASCII, as before */
        }
    }
    return accented;
#else
    (void)text;
    return false;
#endif
}
