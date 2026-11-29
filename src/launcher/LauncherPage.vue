<template>
  <div class="native-page" :style="pageStyle">
    <hole v-if="!rescueEnv.y08_candidate && !errorText && !rescueOpen" class="native-hole" :style="officialInline ? officialHoleStyle : nativeAreaStyle"></hole>
    <surface v-if="rescueEnv.y08_candidate && !errorText && !rescueOpen" ref="fieldSurface" class="field-surface" :style="nativeAreaStyle"></surface>
    <div v-if="officialInline" class="official-backing" :style="officialBackingStyle"></div>
    <div v-if="officialInline" class="official-editor" :style="appearanceStyles.officialPanel">
      <input v-if="officialSingleLine" :key="officialControlKey" ref="officialInput" class="official-input" :style="officialInputStyle" :type="officialSensitive ? 'password' : 'text'" :value="officialInitialText" :inputType="officialInputType" :maxlength="officialLimit" :autofocus="true" :softInputEnable="true" :showCursor="false" cursorColor="transparent" @input="officialInputHandlers.input" @confirm="officialInputHandlers.confirm" />
      <textarea v-else :key="officialControlKey" ref="officialInput" class="official-input" :style="officialInputStyle" :value="officialInitialText" :inputType="officialInputType" :maxlength="officialLimit" :autofocus="true" :softInputEnable="true" :showCursor="false" cursorColor="transparent" @input="officialInputHandlers.input" @confirm="officialInputHandlers.confirm" />
    </div>
    <div v-if="!nativeReady && !y08Pattern && !errorText && !rescueOpen" class="startup-panel" :style="appearanceStyles.panel">
      <text class="startup-title" :style="appearanceStyles.title">{{ appName }}</text>
      <text class="startup-text" :style="appearanceStyles.hint">{{ startupText }}</text>
    </div>
    <div v-if="errorText || rescueOpen" class="failure-panel" :style="appearanceStyles.panel">
      <scroller class="rescue-reader">
        <div class="rescue-content" :style="rescueContentStyle">
          <text :style="appearanceStyles.title">{{ rescueOpen ? '版本回退' : appName }}</text>
          <text v-if="errorText" :style="rescueTextStyle">{{ errorText }}</text>
          <text :style="rescueHintStyle">如果上一个版本可用，可以进行版本回退</text>
          <text v-if="!rescueFromUpdate" :style="rescueHintStyle">{{ rescueReportText }}</text>
          <div v-if="!rescueOpen" key="startup-actions" class="rescue-actions">
            <div class="rescue-control" :style="rescueButtonStyle" @click="retry"><text :style="rescueButtonTextStyle">重新启动</text></div>
            <div class="rescue-control" :style="rescueButtonStyle" @click="openRescue"><text :style="rescueButtonTextStyle">版本回退</text></div>
            <div class="rescue-control" :style="rescueButtonStyle" @click="finish"><text :style="rescueButtonTextStyle">返回</text></div>
          </div>
          <div v-if="rescueOpen" key="downgrade-content">
            <text v-if="!rescueEnv.platform" :style="rescueWarningStyle">无法识别当前设备，请重新启动后重试。</text>
            <text :style="rescueTextStyle">{{ rescueMessage || rescueState.message }}</text>
            <text v-if="rescueState.status === 'downloading'" :style="rescueTextStyle">{{ rescueProgressText }}</text>
            <div class="rescue-actions">
              <div v-if="!rescueBusy" class="rescue-control" :style="rescueButtonStyle" @click="refreshRescue"><text :style="rescueButtonTextStyle">刷新版本</text></div>
              <div v-if="rescueBusy && rescueState.status !== 'installing'" class="rescue-control" :style="rescueButtonStyle" @click="cancelRescue"><text :style="rescueButtonTextStyle">取消</text></div>
              <div v-if="rescueState.ticket" class="rescue-control" :style="rescueButtonStyle" @click="checkRescueInstall"><text :style="rescueButtonTextStyle">核对结果</text></div>
              <div v-if="!rescueBusy" class="rescue-control" :style="rescueButtonStyle" @click="closeRescue"><text :style="rescueButtonTextStyle">{{ rescueFromUpdate ? '返回软件更新' : '返回启动页' }}</text></div>
            </div>
            <div v-for="item in rescueState.releases" :key="item.id" class="rescue-release" :style="rescueReleaseStyle" @click="selectRescue(item)">
              <text :style="rescueTextStyle">{{ item.version }}</text>
              <text :style="rescueHintStyle">{{ rollbackText(item.release_notes) || '此版本暂无更新说明' }}</text>
            </div>
            <text v-if="rescueState.ticket && rescueState.ticket.backup_skipped" :style="rescueWarningStyle">本次回退未创建备份</text>
            <text v-if="rescueState.ticket && rescueState.ticket.backup" :style="rescueHintStyle">{{ '备份位置：' + rescueState.ticket.backup.path }}</text>
          </div>
          <div v-if="!rescueFromUpdate && rescueState.report && rescueState.report.status === 'failed'" class="rescue-control" :style="rescueWideButtonStyle" @click="retryRescueReport"><text :style="rescueButtonTextStyle">重试精简诊断</text></div>
        </div>
      </scroller>
    </div>
    <div v-if="rescueOpen && rescueDialog && rescueSelected" :key="rescueSelected.id+'-'+rescueDialog" class="rescue-dialog" :style="appearanceStyles.panel" @click="holdRescueDialog">
      <scroller class="rescue-dialog-reader">
        <div :style="rescueContentStyle">
          <div class="rescue-dialog-heading">
            <text class="rescue-dialog-title" :style="appearanceStyles.title">{{ rescueDialog === 'direct' ? '确认不备份回退？' : '回退到 ' + rescueSelected.version }}</text>
            <div class="rescue-control" :style="rescueDialogCloseStyle" @click="dismissRescueDialog"><text :style="rescueButtonTextStyle">关闭</text></div>
          </div>
          <text :style="rescueWarningStyle">{{ rescueDialog === 'direct' ? '本次不会创建数据备份。旧版本可能导致聊天、图片和设置丢失或损坏，无法依靠本次操作恢复。' : '老版本可能与现有聊天数据不兼容，导致数据丢失。请选择是否先备份。' }}</text>
          <text v-if="rescueSelected.install_warning" :style="rescueWarningStyle">{{ rollbackText(rescueSelected.install_warning) }}</text>
          <text v-if="!rescueSelected.compatible" :style="rescueHintStyle">此版本的数据兼容性未知或不兼容，继续将强制回退。包身份、架构及完整性仍会校验。</text>
          <text :style="rescueHintStyle">{{ rescueDialog === 'direct' ? '将回退到 ' + rescueSelected.version + '，确定仍要继续吗？' : '备份仅保存在设备内，包含聊天、图片、设置及公共传输文件。备份失败不会安装。旧版的回退入口以旧版自身能力为准。' }}</text>
        </div>
      </scroller>
      <div class="rescue-dialog-actions" :style="rescueDialogFooterStyle">
        <div class="rescue-control rescue-dialog-gap" :style="rescueDialogButtonStyle" @click="rescueDialog === 'direct' ? backRescueDialog() : installRescue(true)"><text :style="rescueButtonTextStyle">{{ rescueDialog === 'direct' ? '返回' : (rescueSelected.compatible ? '备份并安装' : '备份并强制回退') }}</text></div>
        <div class="rescue-control" :style="rescueDangerButtonStyle" @click="rescueDialog === 'direct' ? installRescue(false) : confirmDirectRescue()"><text :style="rescueDangerTextStyle">{{ rescueDialog === 'direct' ? '仍然回退，不备份' : '不备份，直接继续' }}</text></div>
      </div>
    </div>
  </div>
</template>
<script>
import { rescue } from 'penchatRescue'
import { RescueController } from './rescue'
import appConfig from '../../package.json'
import globalModule from 'global'
import { OcrSession } from './ocr'
import { VoiceInput, newVoiceProxy } from './voice'
import { UpdateInstall } from './update'
import pm from 'pm'
import am from '$am'

let generationSeed = 0
let launcher = null
function parse(value) {
  if (typeof value !== 'string') return value
  try { return JSON.parse(value) } catch (err) { return null }
}
// Before the native bridge starts, use the named 100% startup design. Once the
// appearance packet arrives its UiMetrics-resolved logical values replace these
// unchanged; Falcon screen and official field coordinates are never scaled here.
const startupDesign = Object.freeze({ title: 28, body: 21, caption: 20, gap: 14, inset: 32, top: 20, bottom: 25, retryWidth: 180, leaveX: 235, leaveWidth: 120, controlHeight: 45, radius: 12 })
const startupColors = Object.freeze({ background: '#212121', text: '#ececec', muted: '#b4b4b4', surface: '#303030', primaryText: '#212121', caret: '#4ade80' })
function resolvedAppearance(c, m) {
  const pixel = value => value + 'px' // already resolved logical pixels
  return {
    page: { backgroundColor: c.background }, panel: { backgroundColor: c.background },
    officialPanel: { backgroundColor: 'transparent' },
    // A real focused InputConnection owns system editing; LVGL paints the field.
    // Falcon documents opacity for both input controls. Keep nonzero bounds
    // and autofocus instead of hiding/removing the connection.
    officialInput: { backgroundColor: 'transparent', color: 'transparent', opacity: 0, fontSize: pixel(m.caption) },
    title: { color: c.text, fontSize: pixel(m.title) },
    hint: { color: c.muted, fontSize: pixel(m.body), marginTop: pixel(m.gap) },
    failure: { backgroundColor: c.background, paddingLeft: pixel(m.inset), paddingTop: pixel(m.top) },
    retry: { left: pixel(m.inset), bottom: pixel(m.bottom), width: pixel(m.retryWidth), height: pixel(m.controlHeight), borderRadius: pixel(m.radius), backgroundColor: c.text },
    leave: { left: pixel(m.leaveX), bottom: pixel(m.bottom), width: pixel(m.leaveWidth), height: pixel(m.controlHeight), borderRadius: pixel(m.radius), backgroundColor: c.surface },
    primaryText: { color: c.primaryText, fontSize: pixel(m.body) }, text: { color: c.text, fontSize: pixel(m.body) }
  }
}
export default {
  data() { return { y08Pattern: false, rescueOpen: false, rescueFromUpdate: false, rescueForeground: true, rescueEnv: {}, rescueState: { status: 'idle', releases: [], report: {} }, rescueSelected: null, rescueDialog: '', rescueMessage: '', appName: appConfig.name, errorText: '', running: false, visible: true, keyboardOpen: false, nativeReady: false, startupText: '正在打开…', nativeAreaStyle: {}, pageStyle: {}, appearanceStyles: resolvedAppearance(startupColors, startupDesign), appearanceColors: startupColors, officialControlKey: '', officialInputHandlers: {}, officialInline: false, officialHoleStyle: {}, officialBackingStyle: {}, officialInitialText: '', officialSingleLine: false, officialSensitive: false, officialInputType: 'ZhCNPreferred', officialLimit: 4096, officialInputStyle: {} } },
  computed: {
    rescueBusy() { return ['queued','listing','downloading','validating','backing_up','ready_to_install','installing'].includes(this.rescueState.status) },
    rescueContentStyle() { return {padding:(this.rescueEnv.rescue_inset||16)+'px',paddingBottom:Math.max(24,this.rescueEnv.rescue_inset||0)+'px'} },
    rescueTextStyle() { return {fontSize:'20px',color:this.appearanceColors.text,marginTop:'10px'} },
    rescueHintStyle() { return {fontSize:'16px',color:this.appearanceColors.muted,marginTop:'8px'} },
    rescueWarningStyle() { return {fontSize:'18px',color:this.appearanceColors.background==='#ffffff'?'#8d310d':'#ffb78a',marginTop:'12px'} },
    rescueButtonStyle() { const w=this._screen&&this._screen.width,inset=this.rescueEnv.rescue_inset||16;return {width:w?Math.max(92,Math.min(170,(w-inset*2-24)/3))+'px':'auto',height:'48px',marginRight:'8px',marginTop:'12px',borderRadius:'10px',backgroundColor:this.appearanceColors.text} },
    rescueWideButtonStyle() { return {height:'48px',marginTop:'12px',paddingLeft:'12px',paddingRight:'12px',borderRadius:'10px',backgroundColor:this.appearanceColors.text} },
    rescueButtonTextStyle() { return {fontSize:'18px',color:this.appearanceColors.primaryText} },
    rescueDialogButtonStyle() { return {flex:1,height:'48px',borderRadius:'10px',backgroundColor:this.appearanceColors.text} },
    rescueDangerButtonStyle() { return Object.assign({},this.rescueDialogButtonStyle,{backgroundColor:'#b42318'}) },
    rescueDangerTextStyle() { return {fontSize:'18px',color:'#ffffff'} },
    rescueDialogCloseStyle() { return {width:'72px',height:'44px',borderRadius:'10px',backgroundColor:this.appearanceColors.text} },
    rescueDialogFooterStyle() { const inset=this.rescueEnv.rescue_inset||16;return {paddingLeft:inset+'px',paddingRight:inset+'px',paddingTop:'8px',paddingBottom:Math.max(12,inset)+'px'} },
    rescueReleaseStyle() { return {padding:'12px',marginTop:'10px',borderRadius:'10px',backgroundColor:this.appearanceColors.surface} },
    rescueReportText() { const r=this.rescueState.report||{};return ({idle:'精简诊断待发送',pending:'精简诊断待发送',sending:'正在自动上报精简诊断…',sent:'精简诊断已上报',failed:'精简诊断暂未发送，可重试',disabled:'此构建未配置日志上报'})[r.status]||'' },
    rescueProgressText() { const n=this.rescueState.downloaded||0,total=this.rescueState.total||0;return '已下载 '+Math.floor(n/1024)+' KiB'+(total?' / '+Math.floor(total/1024)+' KiB':'') },
  },
  mounted() { this.boot() },
  onNewOptions() { this.resume() },
  onShow() { this.resume() },
  onHide() { this.hidePage() },
  onUnload() { this.detachPage() },
  beforeDestroy() { this.detachPage() },
  methods: {
    rollbackText(value) { return String(value || '').replace(/降级/g,'版本回退') },
    ensureRescueController() {
      if(this._rescueController&&!this._rescueController.disposed)return this._rescueController
      this._rescueController=new RescueController({bridge:rescue,pm,appid:appConfig.appid,isForeground:()=>this.rescueForeground,
        stop:async()=>{await this.stopRuntime(true);this.running=false;clearInterval(this._poll);this._poll=null},
        error:text=>{this.rescueMessage=text;this.rescueState=Object.assign({},this.rescueState,{status:'error'})},status:text=>{this.rescueMessage=text},setTimeout,clearTimeout})
      return this._rescueController
    },
    pollRescue() {
      try {const environment=rescue.bootstrap();this.rescueForeground=am.hasWindowFocus()===true&&!environment.panel_visible&&environment.screen_interactive!==false;this.rescueState=rescue.state();if(this._rescueController)this._rescueController.tick(this.rescueState);if(!this.rescueOpen&&this.rescueState.report&&['sent','failed','disabled'].includes(this.rescueState.report.status)){clearInterval(this._rescuePoll);this._rescuePoll=null}}catch(_){this.rescueMessage='版本回退服务暂不可用，请重试'}
    },
    watchRescue() { if(!this._rescuePoll)this._rescuePoll=setInterval(()=>this.pollRescue(),200);this.pollRescue() },
    openRescue() { this.rescueOpen=true;this.rescueMessage='';this.ensureRescueController();this.watchRescue();this.refreshRescue() },
    async finishBackupRestore(event) {
      if(!this._restoring||event.operation!==this._restoring||this._restoreRestarting||this._disposed)return
      this._restoreFinished=this._restoreFinished||event
      if(!this.visible||this._pageHidden||this._panelVisible||this._screenPowerBlocked||this._windowFocused===false)return
      event=this._restoreFinished;this._restoreFinished=null
      this._restoreRestarting=true
      const generation=this._generation
      try {
        const stopped=await this.stopRuntime(true)
        if(this._disposed||generation!==this._generation||generation!==generationSeed)return
        if(stopped&&stopped.ok===false){this.detachPage();return}
        this.running=false;this.nativeReady=false;this._restoring=''
        clearInterval(this._poll);clearTimeout(this._readyTimer);this._poll=this._readyTimer=null
        this._returnBackupResult={operation:event.operation,ok:event.ok===true,result:event.result||{},message:event.message||''}
        await this.boot()
      } catch (_) {if(!this._disposed&&generation===this._generation&&generation===generationSeed){this._restoring='';this.fail('还原结束后未能重新加载，请点击重新启动')}}
      finally {this._restoreRestarting=false}
    },
    async openRollback(event) {
      if(this._openingRescue||this.rescueOpen||!this.running||!this.nativeReady||this._disposed||this.errorText||typeof event.operation!=='string'||!event.operation)return
      this._openingRescue=true
      const generation=this._generation
      try {
        const result=await this.stopRuntime(true)
        if(this._disposed||generation!==this._generation||generation!==generationSeed)return
        if(result&&result.ok===false)throw new Error('runtime stop rejected')
        this.stopOcr();this.cancelOfficialKeyboard()
        this.running=false;this.nativeReady=false;this._nativeImage=false
        clearInterval(this._poll);clearTimeout(this._readyTimer);this._poll=this._readyTimer=null
        this.setBackPolicy(true);this.setNativeEditorPolicy(false)
        this.rescueFromUpdate=true
        this.openRescue()
      } catch (_) {
        if(!this._disposed&&generation===this._generation&&generation===generationSeed)this.send('rescue.open.result',{operation:event.operation,ok:false})
      } finally {this._openingRescue=false}
    },
    refreshRescue() { if(this.rescueBusy||this.rescueDialog)return;this.rescueSelected=null;this.rescueDialog='';this.rescueMessage='';try{rescue.request('list',{});this.pollRescue()}catch(e){this.rescueMessage=e.message||'版本列表读取失败'} },
    holdRescueDialog() { /* Keep blank dialog taps on this overlay. */ },
    selectRescue(item) { if(!this.rescueBusy&&!this.rescueDialog){this.rescueSelected=item;this.rescueDialog='version'} },
    dismissRescueDialog() { if(!this.rescueBusy){this.rescueDialog='';this.rescueSelected=null} },
    confirmDirectRescue() { if(!this.rescueBusy&&this.rescueDialog==='version'&&this.rescueSelected)this.rescueDialog='direct' },
    backRescueDialog() { if(!this.rescueBusy&&this.rescueDialog==='direct')this.rescueDialog='version' },
    installRescue(backup = true) {
      if(this.rescueBusy||!this.rescueSelected||!this.rescueDialog)return
      if(backup?this.rescueDialog!=='version':this.rescueDialog!=='direct')return
      const selected=this.rescueSelected
      this.rescueDialog='';this.rescueSelected=null
      this.rescueMessage=backup?'正在准备备份并安装…':'正在准备回退，本次不创建备份…'
      this.rescueState=Object.assign({},this.rescueState,{status:'queued'})
      this.ensureRescueController().prepare(selected,{backup,skipBackupConfirmed:!backup})
    },
    cancelRescue() { this.ensureRescueController().cancel();this.rescueMessage='操作已取消' },
    async closeRescue() { if(this.rescueBusy||this.rescueDialog)return;this.ensureRescueController().cancel();this.rescueOpen=false;this.rescueSelected=null;this.rescueDialog='';if(this.rescueFromUpdate){this.rescueFromUpdate=false;this._returnToUpdate=true;await this.boot()} },
    checkRescueInstall() { if(!this.rescueDialog)this.ensureRescueController().check() },
    retryRescueReport() { rescue.report(Object.assign({code:'startup'},this._failureReport,{retry:true}));this.watchRescue() },
    hidePage() {
      if(this._voice)this._voice.cancel()
      if (!this.visible) return
      this.releaseFieldSurface()
      if (this.keyboardOpen && !this.officialInline) this._legacyOfficialHidden = true
      // Some Falcon versions hide our Page before reporting the panel. Yield
      // input immediately; retain the page only with read-only owner evidence.
      this._pageHidden = true
      this._hidePowerSequence = this._powerSequence || 0
      if(!this.running||this._disposed)return
      this._overlayHidden = false;this._hidePending=true
      this.syncWindowFocus(true);this._hidePending=false
    },
    backgroundPage() {
      this.releaseFieldSurface()
      this._pageHidden = this._overlayHidden = false
      this._panelVisible = false
      this.visible = false
      this.syncInputFocus(true)
      this.setBackPolicy(true)
      this.setNativeEditorPolicy(false)
      this.stopOcr()
      this.send('visibility', { visible: false })
      clearInterval(this._poll); this._poll = null
    },
    resume() {
      const wasVisible = this.visible
      this._pageHidden = this._overlayHidden = false
      this._disposed = false;this._detached=false
      this.visible = true
      this.watchInputFocus()
      if(this._restoring){clearInterval(this._poll);this._poll=setInterval(()=>this.poll(),20);this.syncWindowFocus(true);this.poll();if(!launcher.status().alive&&!this._restoreRestarting)this.finishBackupRestore({operation:this._restoring,ok:false,message:'上次还原结果待核对'});return}
      if(this.rescueOpen||this._openingRescue){this.setBackPolicy(true);this.setNativeEditorPolicy(false);if(this.rescueOpen)this.watchRescue();return}
      this.setBackPolicy(false)
      this.setNativeEditorPolicy(!!this._nativeEditor && !this.keyboardOpen)
      if (this.running && (typeof launcher.status !== 'function' || !launcher.status().alive)) {
        this.running = false
        this.errorText = ''
      }
      if (!this.running) { if (!this._starting && !this.errorText) this.boot(); return }
      clearInterval(this._poll)
      this._poll = setInterval(() => this.poll(), 20)
      this.syncWindowFocus(true)
      this.armReadyTimer()
      if (!wasVisible) this.send('visibility', { visible: true })
      this.syncInputFocus(true)
    },
    applyNativeScreen(screen) {
      if(!screen||!Number.isInteger(screen.width)||!Number.isInteger(screen.height)||screen.width<=0||screen.height<=0)
        throw new Error('Invalid Falcon display configuration')
      this._screen=screen
      this.nativeAreaStyle={left:'0px',top:'0px',width:screen.width+'px',height:screen.height+'px'}
      this.updatePageStyle()
    },
    send(type, payload) {
      if (!this.running) return false
      return launcher.send(Object.assign({ v: 1, type, generation: this._generation, requestId: ++this._requestSequence }, payload || {}))
    },
    runtimeToken() { return { runtimeId: this._runtimeId || 0, ownerGeneration: this._generation || 0 } },
    stopRuntime(preservePublic = false) {
      if(this._voice)this._voice.cancel()
      return launcher ? launcher.stop(Object.assign(this.runtimeToken(),{preservePublic})) : Promise.resolve({ok:true})
    },
    armReadyTimer() {
      const readyEpoch=(this._readyEpoch||0)+1;this._readyEpoch=readyEpoch
      clearTimeout(this._readyTimer);this._readyTimer=null
      if(this.nativeReady||!this.running||this._disposed||!this.visible||this._pageHidden||this._windowFocused===false)return
      const generation=this._generation
      this._readyTimer=setTimeout(()=>{
        if(this._readyEpoch!==readyEpoch)return
        this._readyTimer=null
        if(generation!==generationSeed||this._disposed||!this.visible||this._pageHidden||this._windowFocused===false)return
        if(this.running&&!this.nativeReady&&this._generation===generation)this.fail('原生页面启动超时，请重试')
      },15000)
    },
    async boot() {
      if (this._starting || this.running || this._disposed) return
      this._starting = true
      this._startupPhase = 'bootstrap'
      this._startupStage = ''
      this._candidateTouchOpened = false
      this._candidateReported = false
      clearInterval(this._rescuePoll);this._rescuePoll=null;this.rescueOpen=false
      if (this.stopOcr() === false) {
        this._starting = false; this.fail('系统扫描资源尚未释放，请重试'); return
      }
      this.cancelOfficialKeyboard()
      this._generation = ++generationSeed
      this._nativeImage = false; this._navigationSequence = 0; this._displayInfo = null
      this.setBackPolicy(false)
      const generation = this._generation
      this.setNativeEditorPolicy(false)
      this._nativeEditor = null; this._editorPolicySequence = 0;this._penAvailable=false
      this._pageHidden = this._overlayHidden = this._panelVisible = false
      this._powerAvailable = this._screenPowerBlocked = false; this._powerSequence = 0
      this._windowFocused = true; this._windowSequence = 0; this._focusNextCheck = 0; this._focusPending = false; this._overlayStatus = ''
      let retained=null
      try { if(typeof launcher.status==='function')retained=launcher.status() } catch (_) {}
      this.nativeReady=!!(retained&&retained.alive&&retained.ready)
      if(this.nativeReady&&retained.screen)this.applyNativeScreen(retained.screen)
      this.startupText = '正在打开…'
      this._focusSequence = 0; this._focusSent = null; this._focusAt = 0
      this.watchInputFocus()
      this._requestSequence = 0
      this.errorText = ''
      try {
        this.rescueEnv=rescue.bootstrap()
        if(this.rescueEnv.screen)this.applyNativeScreen(this.rescueEnv.screen)
        if(!this.rescueEnv.compatible) {
          const tree=this.rescueEnv.device_tree
          const message=this.rescueEnv.failure==='unsupported_hardware'
            ? tree && tree.family==='ambiguous' ? '设备树的硬件身份存在冲突，请使用版本回退。' : '未能从设备树确认硬件家族，请使用版本回退。'
            : '当前包与设备不匹配，或主程序不可用。'
          throw new Error(message)
        }
        this._startupPhase='module'
        launcher=rescue.loadRuntime()
        this._startupPhase='startup'
        if(this.rescueEnv.y08_candidate) {
          this.nativeReady=false
          this._surfaceObservation=await this.bindFieldSurface(generation)
          if(this._disposed||this._generation!==generation||this._pageHidden)return
          if(this._surfaceObservation!=='pattern_submitted') {
            this.fail('S7 Pro 原生显示区域暂不可用', {startup_failure:'surface_attach',startup_stage:'firmware_verified'})
            return
          }
        }
        this._startupStage='runtime_loaded'
        if (this._disposed) return
        let workspace = String(globalThis.$workspace || '')
        try { let info = pm.getPackageInfo(appConfig.appid); if (typeof info === 'string') info = JSON.parse(info); if (info && info.installPath) workspace = String(info.installPath) } catch (err) {}
        const started = await launcher.start({ workspace, dataDir: String(globalThis.$dataDir || ''), ownerGeneration: generation, observeY08: this.rescueEnv.y08_candidate === true })
        this._startupStage = started && started.ready === true ? 'first_frame_presented' : 'child_started'
        if(started&&started.runtimeId)this._runtimeId=started.runtimeId
        if (this._disposed) {
          if(this._detached) {
            // A late start belongs to the application, not this destroyed Page.
            // Do not detach a newer Page that already mounted the same runtime.
            if(generation===generationSeed)launcher.send({v:1,type:'page.detach',generation})
          } else await this.stopRuntime()
          return
        }
        this.running = true
        let screenPower
        try { screenPower = launcher.systemOverlay().power } catch (_) {}
        this.applyScreenPower(screenPower)
        this.send('init', { ocrCapabilities: this.ocrCapabilities(), reattach: !!(started && started.reused), screenPower })
        if(this.hasVoiceService())this.send('voice.capabilities',{available:true})
        this.send('visibility', { visible: this.visible })
        this.syncInputFocus(true)
        // Arm before polling: Falcon may deliver an already queued ready event
        // during interval registration. A stale timeout cannot close a ready page.
        this.armReadyTimer()
        this._poll = setInterval(() => this.poll(), 20)
      } catch (err) { if(!this._disposed)this.fail(err && err.message ? err.message : String(err)) }
      finally { this._starting = false }
    },
    reportReadyCandidate() {
      const y08Report=this.rescueEnv.y08_candidate && this.rescueEnv.payload &&
        this.rescueEnv.payload.extended_startup_diagnostics===true
      if(this._candidateReported || !this.nativeReady || !this._candidateTouchOpened ||
         !(this.rescueEnv.rockchip_candidate || y08Report))return
      try {
        const report={code:'candidate_ready',startup_stage:'first_frame_presented'}
        if(this.rescueEnv.y08_candidate)report.surface_observation=this._surfaceObservation
        rescue.report(report)
        this._candidateReported=true
      } catch (_) {}
    },
    poll() {
      if(this._disposed||this._openingRescue||this._generation!==generationSeed)return
      try {
        this.syncWindowFocus()
        if(this.rescueEnv.y08_candidate && this._y08Released && this.visible && !this._pageHidden && !this._panelVisible && this._windowFocused!==false && !this._screenPowerBlocked) {
          const ref=this.$refs && this.$refs.fieldSurface
          if(ref && launcher.bindY08Surface(ref, this._generation, false)==='bound')this._y08Released=false
        }
        this.syncInputFocus()
        this.checkOfficialKeyboard()
        if(this._restoring&&this._restoreFinished)this.finishBackupRestore(this._restoreFinished)
        for (const event of launcher.poll(this.runtimeToken()) || []) {
          if (event.generation !== undefined && event.generation !== this._generation && event.type !== 'booted' && event.type !== 'startup' && event.type !== 'fatal' && event.type !== 'exit') continue
          if (event.type === 'booted') {
            const screen = event.screen
            this.applyNativeScreen(screen)
            this.send('display.area', { x: 0, y: 0, width: screen.width, height: screen.height })
          }
          else if (event.type === 'appearance') this.applyAppearance(event)
          else if (event.type === 'startup') { if(event.display)this._displayInfo=event.display; if(event.startup_stage)this._startupStage=event.startup_stage; this.startupText = ({ display: '正在准备显示…', data: '正在读取数据…', interface: '正在准备页面…', frame: '正在显示页面…' })[event.stage] || '正在打开…' }
          else if (event.type === 'ready') {
            this.nativeReady = true
            this.y08Pattern = false
            this._startupStage = 'first_frame_presented'
            this.syncWindowFocus(true)
            this.syncInputFocus(true)
            clearTimeout(this._readyTimer)
            this._readyTimer = null
            if(this._returnBackupResult){this.send('backup.return',this._returnBackupResult);this._returnBackupResult=null}
            if(this._returnToUpdate){this._returnToUpdate=false;this.send('update.open')}
            if(this._pendingUpdateResult){this.send('update.install.result',this._pendingUpdateResult);this._pendingUpdateResult=null}
            this.reportReadyCandidate()
          }
          else if(event.type==='touch.opened') {
            this._candidateTouchOpened=true
            this.reportReadyCandidate()
          }
          else if (event.type === 'field.error' && this.rescueEnv.payload && this.rescueEnv.payload.independent_reporter) {
            try { rescue.report(Object.assign({}, event, {code:'runtime'})) } catch (_) {}
          }
          else if (event.type === 'voice.start') this.startVoice(event)
          else if (event.type === 'voice.finish' && this._voice) this._voice.finish(event.id)
          else if (event.type === 'voice.cancel' && this._voice) this._voice.cancel(event.id)
          else if (event.type === 'editor.state') this.editorState(event)
          else if (event.type === 'navigation.state') this.navigationState(event)
          else if (event.type === 'keyboard.open') this.openKeyboard(event)
          else if (event.type === 'keyboard.edit') this.editOfficial(event)
          else if (event.type === 'keyboard.commit-action') this.commitOfficialAction(event)
          else if (event.type === 'keyboard.field') this.inlineOfficialField(event)
          else if (event.type === 'pen.capabilities') this._penAvailable=event.observer===true
          else if (event.type === 'pen.observe') {
            let ok=false
            try {
              // Native checks actual panel/owner state; local Page flags may
              // lag onHide. Confirm the applied lease through status as well.
              if(!this._disposed&&this.running&&typeof launcher.observePen==='function') {
                const enabled=event.enabled===true,result=launcher.observePen(enabled),status=launcher.status()
                ok=result===true||(status.observer_active===enabled&&status.head_route_error===0)
              }
            } catch (_) {}
            let code=0
            if(!ok)try { code=typeof launcher.observePen==='function' ? (launcher.status().head_route_error||0) : 6 } catch (_) {code=7}
            this.send('pen.observe.result',{requestId:event.requestId,enabled:event.enabled===true,ok,code})
          }
          else if (event.type === 'ocr.prepare') this.startOcr(event, true)
          else if (event.type === 'ocr.pen') { if (this._ocr) this._ocr.pen(event) }
          else if (event.type === 'ocr.start') this.startOcr(event)
          else if (event.type === 'ocr.cancel') this.stopOcr(event.requestId, true)
          else if(event.type==='backup.applying'){this._restoring=event.operation;this.nativeReady=false;this.startupText='正在还原备份…'}
          else if(event.type==='backup.progress'&&this._restoring===event.operation)this.startupText=event.message||'正在还原备份…'
          else if(event.type==='backup.finished')this.finishBackupRestore(event)
          else if (event.type === 'rescue.open') {this.openRollback(event);break}
          else if (event.type === 'update.install') this.installUpdate(event)
          else if (event.type === 'finish') this.finish()
          else if (event.type === 'fatal') { if(!this.errorText&&event.display)this._displayInfo=event.display; this.fail(event.error || '原生页面启动失败',event) }
          else if(event.type==='exit'&&this._restoring){if(!this._restoreRestarting)this.finishBackupRestore({operation:this._restoring,ok:false,message:'上次还原结果待核对'})}
          else if (event.type === 'exit' && !this._updating && this.running) this.fail(event.status < 0 ? '原生程序意外退出，请重试' : `原生程序已退出（${event.status}）`,{exit_pid:event.pid,startup_failure:this.nativeReady?'runtime':this._startupStage==='child_started'?'child_start':'early_exit'})
        }
      } catch (err) { this.fail('原生页面通信失败') }
    },
    watchInputFocus() {
      if (this._focusListener || !am || typeof am.on !== 'function') return
      this._focusListener = () => { this.syncWindowFocus(true); this.syncInputFocus(true) }
      try { am.on('topApp', this._focusListener) } catch (_) {}
      try { am.on('windowAttachState', this._focusListener) } catch (_) {}
    },
    syncInputFocus(force = false) {
      if (!this.running) return
      let active = false
      try { active = this.nativeReady && this.visible && !this._disposed && !this.keyboardOpen && !this._pageHidden && !this._screenPowerBlocked && this._windowFocused !== false && am.hasWindowFocus() === true } catch (_) {}
      // A system overlay owns input, but its transparent pixels still reveal
      // the compositor's lower LVGL layer. Background/official input withdraw it.
      const y08Display = this.rescueEnv.y08_candidate && !this._y08Released && this._windowFocused !== false
      const displayReady = this.rescueEnv.y08_candidate ? y08Display : this.nativeReady
      const displayActive = displayReady && this.visible && !this._disposed && !this.keyboardOpen && !this._screenPowerBlocked
      const now = Date.now()
      const elapsed = now - this._focusAt
      if (!force && active === this._focusSent && displayActive === this._displayFocusSent && elapsed >= 0 && elapsed < 100) return
      const sequence = (this._focusSequence || 0) + 1
      if (this.send('input.focus', { sequence, active, displayActive })) {
        this._focusSequence = sequence; this._focusSent = active; this._displayFocusSent = displayActive; this._focusAt = now
      }
    },
    async installUpdate(ticket) {
      if (this._updating) return
      this._updating = true
      clearTimeout(this._readyTimer); this._readyTimer = null
      this.stopOcr(); this.setNativeEditorPolicy(false)
      try {
        this._updateBridge = new UpdateInstall({
          appid: appConfig.appid, dataDir: String(globalThis.$dataDir || ''), pm, launcher: { stop: () => this.stopRuntime(), install: ticket => launcher.install(ticket) },
          setTimeout, clearTimeout,
          accept: value => this.send('update.install.accepted', { operation: value.operation }),
          status: text => { this.running = false; this.errorText = text },
          installed: async () => { this._updateInstalled = true; launcher.reopen() },
          failed: (value, text) => {
            this._updating = false; this.running = false; this.errorText = ''
            this._pendingUpdateResult = { operation: value.operation, success: false }
            this.boot()
          },
        })
        await this._updateBridge.start(ticket)
      } catch (err) { this._updating = false; this.running = false; this.fail('更新安装交接失败，请重新打开 PenChat') }
    },
    setNativeEditorPolicy(active) {
      try {
        const page = this.$page && this.$page.$npage
        if (!page || typeof page.setSupportTopPanel !== 'function') return false
        const focused = this._windowFocused !== false
        const blocked = focused && (active || (!!this._nativeImage && this.visible && !this._disposed && !this.keyboardOpen))
        page.setSupportTopPanel(!blocked)
        return true
      } catch (_) { return false }
    },
    applyScreenPower(power) {
      if (!power || typeof power.available !== 'boolean' || !Number.isSafeInteger(power.sequence) ||
        power.sequence <= (this._powerSequence || 0)) return
      this._powerAvailable = power.available
      this._screenPowerBlocked = power.available && (power.known !== true || power.awake !== true)
      this._powerSequence = power.sequence
      if(this._screenPowerBlocked)this.releaseFieldSurface()
    },
    syncWindowFocus(force = false) {
      if (!this.running || !this.visible || this._disposed) return
      const now = Date.now()
      if (!force && now < (this._focusNextCheck || 0)) return
      this._focusNextCheck = now + 100
      let focused
      try { if (am && typeof am.hasWindowFocus === 'function') focused = am.hasWindowFocus() } catch (_) {}
      const status = { window_api: !!(am && typeof am.hasWindowFocus === 'function'), window_valid: typeof focused === 'boolean', app_focused: focused === true, panel_api: typeof launcher.systemOverlay === 'function', panel_available: false, panel_supported: false, panel_visible: false }
      // Y07's global panel does not take window focus or trigger onHide. Its
      // actual visibility must also yield the native DRM plane and evdev input.
      try {
        const panel = typeof launcher.systemOverlay === 'function' ? launcher.systemOverlay() : null
        status.panel_available = !!(panel && panel.available === true)
        status.panel_supported = !!(panel && panel.supported === true)
        status.panel_visible = !!(panel && panel.visible === true)
        this.applyScreenPower(panel && panel.power)
        if (panel && panel.supported === true && typeof panel.visible === 'boolean') focused = focused !== false && !panel.visible
      } catch (_) {}
      if (this._screenPowerBlocked) focused = false
      if (focused === false && this._voice) this._voice.cancel()
      if (this._pageHidden) {
        let top
        try { top = am.getTopApp() } catch (_) {}
        const owned = top === appConfig.appid
        if (status.panel_visible || this._screenPowerBlocked) {
          this._overlayHidden = true
        } else if (owned && focused === true && !this._hidePending) {
          this._pageHidden = this._overlayHidden = false
        } else if (typeof top === 'string' && top && !owned &&
          (!this._powerAvailable || (!this._hidePending && this._powerSequence > (this._hidePowerSequence || 0)))) {
          this.backgroundPage(); return
        }
        // Ambiguous focus/ownership is a paused cover, never a teardown timeout.
        if (this._pageHidden) focused = false
      }
      this._panelVisible = status.panel_visible
      const signature = JSON.stringify(status)
      if (signature !== this._overlayStatus && this.send('system.overlay.status', status)) this._overlayStatus = signature
      if (typeof focused !== 'boolean' || (focused === this._windowFocused && !this._focusPending)) return
      this._windowFocused = focused
      this.setBackPolicy(!focused)
      this.setNativeEditorPolicy(!!this._nativeEditor && !this.keyboardOpen)
      if(!focused){clearTimeout(this._readyTimer);this._readyTimer=null}
      else if(!this.nativeReady)this.armReadyTimer()
      if (!focused) {
        if(this._penAvailable&&(this._panelVisible||this._pageHidden||this._screenPowerBlocked))try { if(typeof launcher.observePen==='function')launcher.observePen(true) } catch (_) {}
        this.stopOcr()
      }
      this._focusPending = !this.send('window.focus', { focused, sequence: ++this._windowSequence })
      this.syncInputFocus(true)
    },
    setBackPolicy(allow) {
      try {
        const page = this.$page && this.$page.$npage
        if (!page || typeof page.setSupportBack !== 'function') return false
        page.setSupportBack(allow)
        return true
      } catch (_) { return false }
    },
    navigationState(event) {
      if (event.sequence <= (this._navigationSequence || 0)) return
      this._navigationSequence = event.sequence
      this._nativeImage = event.imageWorkspace === true
      this.setNativeEditorPolicy(!!this._nativeEditor && this.visible && !this.keyboardOpen)
      const allow = !this.visible || this._windowFocused === false
      const ok = this.setBackPolicy(allow)
      this.send('navigation.policy', { sequence: event.sequence, ok, blocked: ok && !allow })
    },
    editorState(event) {
      if (event.sequence <= (this._editorPolicySequence || 0)) return
      this._editorPolicySequence = event.sequence
      this._nativeEditor = event.active ? event.session : null
      this.setBackPolicy(!this.visible || this._windowFocused === false)
      const active = !!event.active && this.visible && this._windowFocused !== false && !this.keyboardOpen
      const ok = this.setNativeEditorPolicy(active)
      this.send('editor.policy', { session: event.session, sequence: event.sequence, ok, blocked: ok && active })
    },
    ocrCapabilities() {
      try {
        if (!this._global) this._global = new globalModule.Global()
        return OcrSession.capabilities(this._global)
      } catch (_) { return { single: false, multi: false } }
    },
    startOcr(event, prepareOnly = false) {
      const failed = error => this.send(prepareOnly ? 'ocr.prepared' : 'ocr.result', {
        requestId: event.requestId, session: event.session, mode: event.mode,
        capture: 1, ok: false, confirmed: false, terminal: true, error
      })
      if (!this.visible || this._windowFocused === false || this.keyboardOpen) { failed('当前无法启动扫描，请返回输入框重试。'); return }
      try {
      if (!this._global) this._global = new globalModule.Global()
      const capabilities = OcrSession.capabilities(this._global)
      this.send('ocr.capabilities', Object.assign({ requestId: event.requestId, session: event.session }, capabilities))
      if (event.mode === 'multi' && !capabilities.multi) {
        // A portrait replacement can still hold the previous registration.
        // Bind cleanup retries to this request before reporting its rejection.
        this._ocrRequest = event.requestId
        const released = this.stopOcr()
        failed(released ? '当前固件未提供多行扫描接口，请使用单行扫描。' : '系统扫描资源尚未释放，请重试。')
        return
      }
      if (this._ocr && this._ocr.pendingCleanup && this.stopOcr() === false) {
        failed('系统扫描资源尚未释放，请重试。')
        return
      }
      const generation = this._generation
      this._ocrRequest = event.requestId
      if (!this._ocr) this._ocr = new OcrSession(this._global, appConfig.appid, (type, data) => {
        if (this._disposed || generation !== this._generation || data.requestId !== this._ocrRequest) return
        this.send(type, data)
      }, (down, sequence) => generation===generationSeed && typeof launcher.ocrStroke === 'function' && launcher.ocrStroke(down, sequence),
      active => generation===generationSeed && typeof launcher.ocrRoute === 'function' && launcher.ocrRoute(active))
      this._ocr.start(event.requestId, { session: event.session, mode: event.mode, continuous: event.continuous, nativePen: event.nativePen === true, prepareOnly })
      } catch (err) {
        this.stopOcr()
        failed('系统 OCR 启动失败，请重试或手动输入。')
      }
    },
    stopOcr(requestId, acknowledge = false) {
      let ok = true
      if (!requestId || requestId === this._ocrRequest || (this._ocr && this._ocr.pendingCleanup && this._ocr.pendingCleanup.requestId === requestId)) {
        if (this._ocr) ok = this._ocr.stop(this._generation!==generationSeed) !== false
        if (ok) { this._ocr = null; this._ocrRequest = null }
      }
      // Already-stopped old IDs are acknowledged without touching a newer lease.
      if (acknowledge) this.send('ocr.stopped', { requestId, ok })
      return ok
    },
    closeKeyboardState(closePanel = true) {
      clearTimeout(this._officialCommitTimer); this._officialCommitTimer = null; this._officialAction = null
      clearTimeout(this._keyboardTimer); this._keyboardTimer = null
      clearInterval(this._keyboardMonitor); this._keyboardMonitor = null
      this._officialControlToken = null; this.officialInline = false; this.officialInitialText = ''; this.officialText = ''; this._officialOwner = ''; this._officialFontSize = 0
      this.keyboardOpen = false
      this.updatePageStyle()
      this._keyboardUuid = ''; this._keyboardRequest = ''; this._keyboardWatchAt = 0; this._keyboardCompleting = false; this._officialOpenConfig = null
      this._legacyOfficialHidden = false; this._legacyOfficialHideAt = 0
      try { if (closePanel && this._generation===generationSeed && typeof launcher.closeOfficialKeyboard === 'function') launcher.closeOfficialKeyboard() } catch (_) {}
    },
    cancelOfficialKeyboard(error = '') {
      if (!this.keyboardOpen) return
      const requestId = this._keyboardRequest, uuid = this._keyboardUuid
      const retained = this.officialInline, text = retained ? this.officialText : ''
      // Clear identity before closing: Falcon may emit its cancellation inline.
      this.closeKeyboardState()
      try { if (this._global && uuid && this._global.closeTextEdit) this._global.closeTextEdit(uuid) } catch (_) {}
      const result = { requestId, confirmed: retained && !error, retained, error }
      if (retained) result.text = text
      this.send('keyboard.result', result)
    },
    inlineOfficialForeground(state) {
      if (!this.visible || this._disposed || this._screenPowerBlocked) return false
      try {
        const overlay = typeof launcher.systemOverlay === 'function' ? launcher.systemOverlay() : null
        if (overlay && overlay.power && overlay.power.available && (overlay.power.known !== true || overlay.power.awake !== true)) return false
        if (overlay && overlay.supported && overlay.visible) return false
        if (!overlay || !overlay.supported || !am || typeof am.getTopApp !== 'function')
          return state.foreground === true && this._windowFocused !== false
        const top = am.getTopApp()
        if (typeof top !== 'string' || !top) return false
        // A system IME may own the top window while our page remains shown.
        // Remember only the first IME owner during this request's opening window.
        if (top !== appConfig.appid && !this._officialOwner && Date.now() <= this._officialDeadline)
          this._officialOwner = top
        return top === appConfig.appid || top === this._officialOwner
      } catch (_) { return false }
    },
    checkOfficialKeyboard() {
      if (!this.keyboardOpen || this._keyboardCompleting || this._pageHidden || this._panelVisible || this._screenPowerBlocked || (!this.officialInline && !this.visible) || !this._keyboardWatchAt || Date.now() < this._keyboardWatchAt) return
      this._keyboardWatchAt = Date.now() + 200
      try {
        const state = launcher.officialKeyboard()
        if (this.officialInline) {
          if (state && state.supported && state.visible) {
            // Invalid geometry must not renew the native top-region lease.
            // Falcon retains the configured full-screen input coordinates.
            if (!this._screen || !Number.isInteger(state.height) || state.height <= 0 || state.height >= this._screen.height - 100) {
              const now = Date.now()
              if ((!this._officialSeen && now >= this._officialDeadline) ||
                  (this._officialSeen && now - this._officialValidLayoutAt >= 750))
                this.cancelOfficialKeyboard('官方键盘高度无效，已恢复内置键盘')
              return
            }
            const height = this._screen.height - state.height
            if ((!this._officialNativeCaret || parseInt(this.officialHoleStyle.height,10)>height) && this.officialHoleStyle.height !== height + 'px')
              this.officialHoleStyle = Object.assign({}, this.nativeAreaStyle, { height: height + 'px' })
            this.updateOfficialBacking()
            this._officialValidLayoutAt = Date.now()
            this._officialSeen = true
            // Register the vendor's confirmation result only after the proxy
            // owns a real InputConnection. Do not supply or rewrite its text.
            if (!this._keyboardUuid && this._officialOpenConfig) {
              const uuid = this._global.startTextEdit(this._officialOpenConfig)
              if (typeof uuid !== 'string' || !uuid) throw new Error('official request rejected')
              this._keyboardUuid = uuid
            }
            this.send('keyboard.layout', { requestId: this._keyboardRequest, height: state.height, foreground: this.inlineOfficialForeground(state) })
            const input = this.$refs && this.$refs.officialInput
            const requestId = this._keyboardRequest, generation = this._generation, editSequence = this._officialEditSequence
            if (input && input.getCursorPosition && !this._officialCursorPending) {
              this._officialCursorPending = true
              input.getCursorPosition(position => {
                if (!this.keyboardOpen || !this.officialInline || requestId !== this._keyboardRequest || generation !== this._generation) return
                this._officialCursorPending = false
                if (editSequence !== this._officialEditSequence) return
                const cursor = Number.isInteger(position) ? position : position && position.cursorPosition
                if (Number.isInteger(cursor)) this._officialCursor = cursor
                if (Number.isInteger(cursor)) this.send('keyboard.change', { requestId, text: this.officialText, cursorIndex: cursor })
              })
            }
          } else if (this._officialSeen || Date.now() >= this._officialDeadline) {
            this.cancelOfficialKeyboard(this._officialSeen ? '' : '官方键盘未能显示，已恢复内置键盘')
          }
        } else if (state && state.supported && state.visible) {
          this._officialSeen = true; this._legacyOfficialHideAt = 0
        } else if (this._officialSeen || this._legacyOfficialHidden) {
          // The vendor can hide its panel before delivering confirmation.
          // Let the UUID-matched result win; a real dismissal is not a failure.
          const now = Date.now()
          if (!this._legacyOfficialHideAt) this._legacyOfficialHideAt = now
          else if (now - this._legacyOfficialHideAt >= 400) this.cancelOfficialKeyboard()
        } else if (Date.now() >= this._officialDeadline)
          this.cancelOfficialKeyboard('官方键盘未能显示，已恢复内置键盘')
      } catch (_) { this.cancelOfficialKeyboard('官方键盘状态异常，已恢复内置键盘') }
    },
    updateOfficialBacking() {
      if (!this._screen) return
      const top=Math.max(0,Math.min(this._screen.height,parseInt(this.officialHoleStyle.height,10)||0))
      // Shrinking a Falcon hole can leave its old transparent pixels intact.
      // Paint an explicit page-layer backing below the native boundary; the
      // separate system IME remains above it, and the focused proxy is retained.
      const style=Object.assign({},this.nativeAreaStyle,{width:this._screen.width+'px',top:top+'px',height:(this.officialInline&&top>0?this._screen.height-top:0)+'px',backgroundColor:this.appearanceColors.background})
      if(Object.keys(style).some(key=>style[key]!==this.officialBackingStyle[key]))this.officialBackingStyle=style
    },
    updatePageStyle() {
      // Native's independent top-region plane paints the retained official page.
      // Native acknowledges the hole boundary after positioning its plane. Keep
      // theme backing below the composer, including any gap before the IME. Its floating preedit
      // extends outside the keyboard bounds and must be erased on selection.
      const page = Object.assign({}, this.nativeAreaStyle, this.appearanceStyles.page || {})
      if (Object.keys(page).some(key => page[key] !== this.pageStyle[key]) || Object.keys(page).length !== Object.keys(this.pageStyle).length) this.pageStyle = page
      this.updateOfficialBacking()
    },
    applyAppearance(event) {
      if (!event || !['dark', 'light'].includes(event.mode)) return
      const c = event.colors || {}, m = event.metrics || {}
      const colors = ['background', 'text', 'muted', 'surface', 'primaryText', 'caret']
      const sizes = ['title', 'body', 'caption', 'gap', 'inset', 'top', 'bottom', 'retryWidth', 'leaveX', 'leaveWidth', 'controlHeight', 'radius']
      if (!colors.every(k => typeof c[k] === 'string' && /^#[0-9a-fA-F]{6}$/.test(c[k])) ||
          !sizes.every(k => Number.isInteger(m[k]) && m[k] >= 0 && m[k] <= 4096)) return
      this.appearanceColors = c
      this.appearanceStyles = resolvedAppearance(c, m)
      this.updatePageStyle()
      if (this.officialInline) {
        const style = Object.assign({}, this.officialInputStyle, this.appearanceStyles.officialInput)
        if (this._officialFontSize) style.fontSize = this._officialFontSize + 'px'
        if (Object.keys(style).some(key => style[key] !== this.officialInputStyle[key])) this.officialInputStyle = style
      }
    },
    inlineOfficialField(field) {
      if (!this.officialInline || field.requestId !== this._keyboardRequest) return
      if (![field.x, field.y, field.width, field.height].every(Number.isFinite) || field.width <= 0 || field.height <= 0) return
      // Native supplies the focused field's resolved pixel size, including UI/text
      // scaling. Caption metrics cannot represent Composer/FieldValue/Button.
      if (Number.isFinite(field.fontSize) && field.fontSize > 0 && field.fontSize <= 4096) this._officialFontSize = field.fontSize
      // Keep a focused connection, but one owner for visible native text gestures.
      this._officialNativeCaret=field.nativeCaret===true
      if(this._officialNativeCaret && Number.isInteger(field.holeHeight) && field.holeHeight>=0 && field.holeHeight<this._screen.height) {
        const height=field.holeHeight+'px'
        if(this.officialHoleStyle.height!==height)this.officialHoleStyle=Object.assign({},this.nativeAreaStyle,{height})
        this.updateOfficialBacking()
      }
      const proxy = field.nativeCaret ? { x: this._screen.width - 1, y: 0, width: 1, height: 1 } : field
      const style = Object.assign({}, this.appearanceStyles.officialInput || {}, { left: proxy.x + 'px', top: proxy.y + 'px', width: proxy.width + 'px', height: proxy.height + 'px' })
      if (this._officialFontSize) style.fontSize = this._officialFontSize + 'px'
      // Layout and cursor reports may echo unchanged field bounds. Keep the
      // Falcon input's style identity while its InputConnection is active.
      if (Object.keys(style).some(key => style[key] !== this.officialInputStyle[key])) this.officialInputStyle = style
    },
    openInlineOfficial(event) {
      // Portrait uses a transparent Falcon proxy to retain the real system
      // InputConnection. The retained LVGL field paints text and caret, while
      // Falcon alone owns IME editing and touch/cursor input in these bounds.
      // Do not also enable native touch: that would create two caret owners.
      // Falcon owns the live buffer. Its value property seeds a new control;
      // feeding @input back through that property can replace the active text
      // and relayout the system InputConnection on every edit. Keep the live
      // result outside Vue data and leave the seed fixed until this edit closes.
      this._officialCursor = event.cursorIndex || 0
      this._officialInputTime = 0; this._officialRange = null; this._officialEditSequence = 0; this._officialApplyingEdit = false; this._officialExpectedEdit = null
      this.officialText = event.text || ''
      this.officialInitialText = this.officialText
      this.officialSingleLine = !event.multiline
      this.officialSensitive = event.sensitive === true
      this.officialInputType = event.inputType || 'ZhCNPreferred'
      this.officialLimit = event.maxlength || 4096
      const token = {}, ownerRequest = this._keyboardRequest, ownerGeneration = this._generation
      this._officialControlToken = token
      this.officialControlKey = ownerGeneration + ':' + ownerRequest
      const ownsControl = () => this.keyboardOpen && this.officialInline && this._officialControlToken === token && this._keyboardRequest === ownerRequest && this._generation === ownerGeneration
      this.officialInputHandlers = {
        input: value => { if (ownsControl()) this.inlineOfficialInput(value) },
        confirm: value => { if (ownsControl()) this.finishInlineOfficial(value) }
      }
      this._officialFontSize = 0
      this.officialHoleStyle = Object.assign({}, this.nativeAreaStyle, { height: '0px' })
      this.officialInline = true
      this.updatePageStyle()
      this.inlineOfficialField(Object.assign({ requestId: this._keyboardRequest }, event.field || {}))
      const requestId = this._keyboardRequest, generation = this._generation
      this.$nextTick(() => {
        if (!this.keyboardOpen || this._keyboardRequest !== requestId || generation !== this._generation) return
        const input = this.$refs && this.$refs.officialInput
        if (input && input.setCursorPosition) input.setCursorPosition(event.cursorIndex || 0)
      })
      this._officialSeen = false; this._officialValidLayoutAt = 0; this._officialCursorPending = false; this._officialOwner = ''
      this._officialDeadline = Date.now() + 3000
      this._keyboardWatchAt = Date.now() + 100
      this._keyboardMonitor = setInterval(() => this.checkOfficialKeyboard(), 200)
    },
    editOfficial(event) {
      if (!this.keyboardOpen || !this.officialInline || this._keyboardCompleting || event.requestId !== this._keyboardRequest ||
          !Number.isInteger(event.sequence) || event.sequence <= this._officialEditSequence) return
      this._officialEditSequence = event.sequence
      const input = this.$refs && this.$refs.officialInput
      const reply = ok => this.send('keyboard.edit.result', { requestId: event.requestId, sequence: event.sequence, ok, text: this.officialText })
      const start=event.selectionStart, end=event.selectionEnd, cursor=event.cursorIndex
      try {
        const state=launcher.officialKeyboard()
        if (!state || !state.visible || !this.inlineOfficialForeground(state) || event.base !== this.officialText ||
            typeof event.text !== 'string' || ![start,end,cursor].every(Number.isInteger) || start<0 || start>end || end>event.text.length || cursor<0 || cursor>event.text.length ||
            (event.uncommitted && !(this._officialInputTime>=event.keyEventTime)) || !input || !input.setCursorPosition || !input.commitText) {reply(false);return}
        this._officialApplyingEdit=true
        if(event.text!==this.officialText){this._officialExpectedEdit={text:event.text,cursor};this.officialText=event.text;input.commitText(event.text)}
        this._officialRange=start<end?{start,end,text:event.text}:null
        this._officialCursor=start<end?end:cursor
        input.setCursorPosition(this._officialCursor)
        this._officialApplyingEdit=false;reply(true)
      } catch (_) {this._officialApplyingEdit=false;this._officialRange=null;reply(false)}
    },
    inlineOfficialInput(value) {
      if (!this.keyboardOpen || !this.officialInline || this._officialApplyingEdit) return
      const previous=this.officialText

      if (typeof value === 'string') this.officialText = value
      else if (value && typeof value.value === 'string') this.officialText = value.value
      else if (value && typeof value.text === 'string') this.officialText = value.text
      let cursorIndex = value && Number.isInteger(value.cursorPosition) ? value.cursorPosition : this._officialCursor
      if (!(value && Number.isInteger(value.cursorPosition)) && previous!==this.officialText) {
        let suffix=0
        while(suffix<previous.length && suffix<this.officialText.length && previous[previous.length-1-suffix]===this.officialText[this.officialText.length-1-suffix]) ++suffix
        cursorIndex=this.officialText.length-suffix
        const at=this._officialCursor, delta=this.officialText.length-previous.length
        if(Number.isInteger(at) && at>=0 && at<=previous.length) {
          if(delta>=0 && this.officialText.slice(0,at)===previous.slice(0,at) && this.officialText.slice(at+delta)===previous.slice(at))cursorIndex=at+delta
          else if(delta<0 && at+delta>=0 && this.officialText.slice(0,at+delta)===previous.slice(0,at+delta) && this.officialText.slice(at+delta)===previous.slice(at))cursorIndex=at+delta
        }
        // A UTF-16 cursor must not split a supplementary character.
        if(cursorIndex>0 && cursorIndex<this.officialText.length && /[\uD800-\uDBFF]/.test(this.officialText[cursorIndex-1]) && /[\uDC00-\uDFFF]/.test(this.officialText[cursorIndex])) ++cursorIndex
      }
      if(!Number.isInteger(cursorIndex))cursorIndex=this.officialText.length
      if(this._officialExpectedEdit && this.officialText===this._officialExpectedEdit.text) {
        cursorIndex=this._officialExpectedEdit.cursor;this._officialExpectedEdit=null
      }
      const range=this._officialRange
      if(range && this.officialText!==previous) {
        this._officialRange=null
        // The system exposes a cursor, not a selection API. Replace the native
        // selection only after an actual committed edit, never while composing.
        const next=this.officialText, delta=next.length-previous.length
        let replacement=null
        if(previous===range.text && delta>=0 && next.slice(0,range.end)===previous.slice(0,range.end) && next.slice(range.end+delta)===previous.slice(range.end))
          replacement=next.slice(range.end,range.end+delta)
        else if(previous===range.text && delta<0 && next.slice(0,range.end+delta)===previous.slice(0,range.end+delta) && next.slice(range.end+delta)===previous.slice(range.end)) replacement=''
        if(replacement!==null) {
          const input=this.$refs&&this.$refs.officialInput
          this.officialText=previous.slice(0,range.start)+replacement+previous.slice(range.end)
          cursorIndex=range.start+replacement.length
          this._officialExpectedEdit={text:this.officialText,cursor:cursorIndex}
          this._officialApplyingEdit=true
          try {input.commitText(this.officialText);input.setCursorPosition(cursorIndex)} finally {this._officialApplyingEdit=false}
        }
      }
      this._officialCursor=cursorIndex
      const change = { requestId: this._keyboardRequest, text: this.officialText, cursorIndex }
      if (typeof value === 'string' || (value && (typeof value.value === 'string' || typeof value.text === 'string'))) change.inputEventTime = this._officialInputTime = Date.now()
      this.send('keyboard.change', change)
    },
    commitOfficialAction(event) {
      if (!this.keyboardOpen || !this.officialInline || this._keyboardCompleting || this._officialAction || event.requestId !== this._keyboardRequest ||
          typeof event.actionId !== 'string' || !event.actionId || !['attachments', 'send', 'effort', 'menu'].includes(event.action)) return
      const requestId = this._keyboardRequest, generation = this._generation
      try {
        const state = launcher.officialKeyboard()
        if (!state || !state.visible || !this.inlineOfficialForeground(state)) {
          this.send('keyboard.action.error', { requestId, actionId: event.actionId }); return
        }
      } catch (_) { this.send('keyboard.action.error', { requestId, actionId: event.actionId }); return }
      const input = this.$refs && this.$refs.officialInput
      this._officialAction = event
      const failed = (message = '未能确认官方输入，请重试') => {
        if (!this.keyboardOpen || this._keyboardRequest !== requestId || this._generation !== generation || !this._officialAction || this._officialAction.actionId !== event.actionId) return
        clearTimeout(this._officialCommitTimer); this._officialCommitTimer = null; this._officialAction = null
        this.send('keyboard.action.error', { requestId, actionId: event.actionId })
        try { if (this._global && this._global.showToast) this._global.showToast(message) } catch (_) {}
      }
      if (event.uncommitted && !(Number.isFinite(event.keyEventTime) && this._officialInputTime >= event.keyEventTime)) { failed('请先完成选词或确认官方输入，再点击操作'); return }
      this._officialCommitTimer = setTimeout(failed, 1500)
      try {
        if (!input || !input.commitComplete) { failed(); return }
        input.commitComplete()
      } catch (_) { failed() }
    },
    finishInlineOfficial(value) {
      if (!this.keyboardOpen || !this.officialInline || this._keyboardCompleting) return
      this.inlineOfficialInput(value)
      this._keyboardCompleting = true
      const requestId = this._keyboardRequest, generation = this._generation
      const actionId = this._officialAction && this._officialAction.actionId
      clearTimeout(this._officialCommitTimer); this._officialCommitTimer = null
      // Finish after the system IME's confirm callback has unwound.
      this._keyboardTimer = setTimeout(() => {
        this._keyboardCompleting = false
        if (!this.keyboardOpen || this._keyboardRequest !== requestId || this._generation !== generation) return
        const text = this.officialText
        this.closeKeyboardState()
        const result = { requestId, confirmed: true, text }
        if (actionId) result.actionId = actionId
        this.send('keyboard.result', result)
      }, 0)
    },
    hasVoiceService() {
      if(this.rescueEnv.voice_trial===true)return true
      if(typeof this.rescueEnv.voice_service_version!=='string')return false
      try {
        const service=parse(pm.getPackageInfo('8001670668055425'))
        return service && service.version===this.rescueEnv.voice_service_version
      } catch (_) { return false }
    },
    startVoice(event) {
      if (!this.hasVoiceService() || this._disposed || !this.visible ||
          this._pageHidden || this._windowFocused === false || this._screenPowerBlocked || this.keyboardOpen) {
        this.send('voice.result', { id:event.id, editor:event.editor, state:'unavailable' })
        return
      }
      if (!this._voice) this._voice = new VoiceInput(newVoiceProxy, result => this.send('voice.result', result))
      this._voice.start(event.id,event.editor)
    },
    openKeyboard(event) {
      if (this.keyboardOpen || !this.visible || this._windowFocused === false) { this.send('keyboard.result', { requestId: event.requestId, confirmed: false, error: '当前无法打开官方键盘' }); return }
      this.setNativeEditorPolicy(false)
      this.stopOcr()
      this.keyboardOpen = true
      this.syncInputFocus(true)
      this.setBackPolicy(false)
      this._keyboardRequest = event.requestId
      const generation = this._generation
      try {
        if (!this._global) this._global = new globalModule.Global()
        if (!this._editFinished) {
          this._editFinished = (uuid, json) => {
            const data = parse(json === undefined ? uuid : json) || {}
            const callbackUuid = json === undefined ? this._keyboardUuid : uuid
            if (!this.keyboardOpen || String(callbackUuid) !== String(this._keyboardUuid)) return
            const requestId = this._keyboardRequest
            if (this.officialInline) {
              if (data.editConfirmed === true || data.editConfirmed === 'true') this.finishInlineOfficial()
              else {
                this._keyboardCompleting = true
                this._keyboardTimer = setTimeout(() => {
                  this._keyboardCompleting = false
                  if (this.keyboardOpen && this._keyboardRequest === requestId) this.cancelOfficialKeyboard()
                }, 0)
              }
              return
            }
            // The official confirm/cancel handler owns its window teardown.
            // Hiding it reentrantly here can destroy the executing IME page.
            this.closeKeyboardState(false)
            this.send('keyboard.result', { requestId, confirmed: data.editConfirmed === true || data.editConfirmed === 'true', text: String(data.text !== undefined ? data.text : data.content || ''), cursorIndex: data.cursorIndex })
          }
          this._global.textEditFinished.on(this._editFinished)
        }
        if (event.inline !== false && this._screen && this._screen.height > this._screen.width) {
          this._officialOpenConfig = JSON.stringify({ inputType: event.inputType || 'ZhCNPreferred', confirmButtonDisabledOnTextEmpty: false, enterButtonText: '确认' })
          this.openInlineOfficial(event); return
        }
        const start = () => {
          this._keyboardTimer = null
          if (!this.keyboardOpen || this._keyboardRequest !== event.requestId || this._generation !== generation || this._disposed) return
          try {
            this._officialSeen = false; this._legacyOfficialHidden = false; this._legacyOfficialHideAt = 0
            this._officialDeadline = Date.now() + 2000
            const uuid = this._global.startTextEdit(JSON.stringify({ text: event.text || '', placeholder: event.placeholder || '请输入', inputType: event.inputType || 'ZhCNPreferred', maxlength: event.maxlength || 4096, autofocus: true, showCursor: true, multiLinesEditVisible: event.multiline === true, cursorIndex: event.cursorIndex || 0, confirmButtonDisabledOnTextEmpty: false, enterButtonText: '确认' }))
            if (typeof uuid !== 'string' || !uuid) throw new Error('official editor rejected request')
            this._keyboardUuid = uuid
            this._keyboardWatchAt = typeof launcher.officialKeyboard === 'function' ? Date.now() + 100 : 0
          } catch (_) { this.cancelOfficialKeyboard('未能打开官方键盘，输入已保留') }
        }
        start()
      } catch (_) { this.cancelOfficialKeyboard('未能打开官方键盘，输入已保留') }
    },
    async bindFieldSurface(generation) {
      let observation='element_missing'
      this._y08Released=true
      for (let attempt=0; attempt<20; ++attempt) {
        await new Promise(resolve => setTimeout(resolve, 32))
        if(this._disposed || this._generation!==generation || this._pageHidden)return 'detached'
        const view=this.$refs && this.$refs.fieldSurface
        if(!view)continue
        if(typeof launcher.bindY08Surface!=='function')return 'surface_abi'
        observation=launcher.bindY08Surface(view,generation,true)
        if(observation==='bound') {
          this._y08Released=false
          this.y08Pattern=true
          await new Promise(resolve => setTimeout(resolve, 350))
          if(this._disposed||this._generation!==generation||this._pageHidden)return 'detached'
          return 'pattern_submitted'
        }
        if(observation!=='pending')break
      }
      return observation==='pending'?'surface_not_attached':observation
    },
    releaseFieldSurface() {
      if(!this.rescueEnv.y08_candidate || this._y08Released)return
      this._y08Released=true
      this.y08Pattern=false
      try {launcher.releaseY08Surface(this._generation)}catch(_){}
    },
    fail(message, details = {}) {
      if(this.errorText)return // Retain the first failure until an explicit retry.
      const failureCode=this.rescueEnv.failure||(this.nativeReady?'runtime':String(message).includes('超时')?'timeout':this._startupPhase==='module'?'module':'startup')
      let category = details.startup_failure
      let completedStage = details.startup_stage || this._startupStage
      if (!category && this._startupPhase === 'startup' && !this.running) {
        try {
          const status = launcher.status()
          category = status.startup_failure
          if (category && status.startup_stage) completedStage = status.startup_stage
        } catch (_) {}
      }
      if (!category && failureCode === 'unsupported_hardware') category = 'hardware_identity'
      if (!category && failureCode === 'module') category = 'runtime_load'
      if (!category && failureCode === 'timeout') category = this._startupStage === 'interface_initialized' ? 'first_frame_timeout' : 'startup_timeout'
      this._failureReport = {code:failureCode,startup_stage:completedStage,startup_failure:category}
      if(Number.isInteger(details.exit_pid)&&details.exit_pid>0)this._failureReport.exit_pid=details.exit_pid
      if(this.rescueEnv.y08_candidate)this._failureReport.surface_observation=this._surfaceObservation
      this.releaseFieldSurface()
      this._nativeImage = false
      this.setBackPolicy(true)
      this.setNativeEditorPolicy(false)
      this.stopOcr()
      this.cancelOfficialKeyboard()
      if (this._disposed) return
      this.errorText = message
      this.running = false
      clearInterval(this._poll); clearTimeout(this._readyTimer)
      this._poll = null; this._readyTimer = null
      this.stopRuntime(true).catch(() => {})
      try{rescue.report(this._failureReport);this.watchRescue()}catch(_){}
    },
    async retry() { if (this._updateInstalled) { rescue.reopen(); return }; if (this._starting) return; await this.stopRuntime(true); this.running = false; this.boot() },
    finish() {
      if(this._generation!==generationSeed){this.detachPage();return}
      this.dispose()
      if(am&&typeof am.closeApp==='function')am.closeApp(appConfig.appid,false)
      else this.$page.finish()
    },
    detachPage() {
      if(this._voice)this._voice.cancel()
      this.releaseFieldSurface()
      clearInterval(this._rescuePoll);this._rescuePoll=null
      if(this._rescueController)this._rescueController.dispose()
      if(this._disposed)return
      // Page destruction is not application exit. Native/module ownership lasts
      // until explicit finish or destruction of the application's JS context.
      this._pageHidden=true;this._windowFocused=false;this.syncInputFocus(true)
      this.send('window.focus',{focused:false,sequence:++this._windowSequence})
      this.send('page.detach')
      this.stopOcr();this.cancelOfficialKeyboard()
      clearInterval(this._poll);clearTimeout(this._readyTimer)
      this._poll=this._readyTimer=null
      if(this._focusListener&&am&&typeof am.off==='function') {
        try{am.off('topApp',this._focusListener)}catch(_){}
        try{am.off('windowAttachState',this._focusListener)}catch(_){}
      }
      this._focusListener=null;this._disposed=true;this._detached=true;this.running=false
    },
    dispose() {
      if(this._voice)this._voice.cancel()
      clearInterval(this._rescuePoll);this._rescuePoll=null
      if(this._rescueController)this._rescueController.dispose()
      if (this._disposed && !this._detached) return
      if(this._detached){this.running=true;this._detached=false;}
      this.releaseFieldSurface()
      this._nativeImage = false
      this.setBackPolicy(true)
      this.setNativeEditorPolicy(false)
      this._nativeEditor = null
      this.cancelOfficialKeyboard()
      this._disposed = true
      this.syncInputFocus(true)
      if (this._focusListener && am && typeof am.off === 'function') {
        try { am.off('topApp', this._focusListener) } catch (_) {}
        try { am.off('windowAttachState', this._focusListener) } catch (_) {}
      }
      this._focusListener = null
      if (this._updateBridge) this._updateBridge.dispose()
      this.stopOcr()
      this.send('exit')
      this.running = false
      clearInterval(this._poll); clearTimeout(this._readyTimer)
      if (this._global && this._editFinished) this._global.textEditFinished.off(this._editFinished)
      if (this._global && this._keyboardUuid && this._global.closeTextEdit) this._global.closeTextEdit(this._keyboardUuid)
      this._editFinished = null
      this._keyboardUuid = ''
      this.keyboardOpen = false
      this.stopRuntime().catch(() => {})
    },
  },
}
</script>
<style lang="less" scoped>
.native-page { width: 100vw; height: 100vh; position: relative; }
.native-hole { position: absolute; left: 0px; top: 0px; width: 100%; height: 100%; }
.official-backing { position: absolute; left: 0px; }
.official-editor { position: absolute; left: 0px; top: 0px; width: 100%; height: 100%; }
.official-input { position: absolute; padding: 0px; }
.startup-panel { position: absolute; left: 0px; top: 0px; width: 100%; height: 100%; justify-content: center; align-items: center; }
.startup-title { }
.startup-text { }
.failure-panel { position: absolute; left: 0px; top: 0px; width: 100%; height: 100%; }
.rescue-reader { width: 100%; height: 100%; }
.rescue-content { width: 100%; }
.field-surface { position: absolute; left: 0; top: 0; }
.rescue-actions { flex-direction: row; flex-wrap: wrap; }
.rescue-control { justify-content: center; align-items: center; }
.rescue-release { }
.rescue-dialog { position: absolute; left: 0px; top: 0px; width: 100%; height: 100%; }
.rescue-dialog-reader { flex: 1; width: 100%; }
.rescue-dialog-heading { flex-direction: row; align-items: center; }
.rescue-dialog-title { flex: 1; margin-right: 12px; }
.rescue-dialog-actions { flex-direction: row; }
.rescue-dialog-gap { margin-right: 8px; }
.failure-title { }
.failure-text { }
.retry { position: absolute; justify-content: center; align-items: center; }
.leave { position: absolute; justify-content: center; align-items: center; }
.retry-label { }
.retry-text { }
</style>
