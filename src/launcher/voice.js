const serviceUrl = 'falcon://8001670668055425/record-service'
const kind = 'shortzy'

function receive(data) {
  if (typeof data !== 'string') return data
  if (data.length > 65536) return null
  try { return JSON.parse(data) } catch (_) { return null }
}

// One foreground editor owns the service connection. Keep the service wire
// here and publish only a request ID, status, and the recognized text.
export class VoiceInput {
  constructor(createProxy, publish, timers = { setTimeout, clearTimeout }) {
    this.createProxy = createProxy
    this.publish = publish
    this.timers = timers
    this.current = null
  }
  async start(id, editor) {
    if (this.current) return
    const task = { id, editor, timer: null, quiet: null, proxy: null, state: 'connecting', final: [], draft: '', tokens: [] }
    this.current = task
    this.emit(task, 'connecting')
    this.deadline(task, 5000)
    try {
      const proxy = await this.createProxy()
      if (this.current !== task) return
      task.proxy = proxy
      proxy.onDisconnected = () => this.end(task, 'unavailable')
      proxy.onConnected = () => this.connected(task)
      proxy.connect(serviceUrl)
    } catch (_) { this.end(task, 'unavailable') }
  }
  connected(task) {
    if (this.current !== task || task.state !== 'connecting') return
    const proxy = task.proxy
    try {
      task.tokens.push(proxy.on('shortAsrResultChanged', data => this.result(task, data)))
      task.tokens.push(proxy.on('shortServiceStateChanged', data => {
        if (this.current === task && task.state === 'listening' && Number(data) === 1) this.emit(task, 'listening')
      }))
      task.state = 'starting'
      proxy.sendCommand('startSpeech', { anyThing: 'fromIMIndexStart', speechType: kind }, response => {
        if (this.current !== task || task.state !== 'starting') return
        if (response === false || response === 'false') {
          task.stopped = true
          this.end(task, 'unavailable')
          return
        }
        this.ready(task)
      })
    } catch (_) { this.end(task, 'unavailable') }
  }
  ready(task) {
    task.state = 'listening'
    this.deadline(task, 45000)
    this.emit(task, 'listening')
  }
  result(task, data) {
    if (this.current !== task || !['starting', 'listening', 'stopping'].includes(task.state)) return
    const parsed = receive(data)
    const line = parsed && Array.isArray(parsed.result) && parsed.result[0] && parsed.result[0].st
    if (!line || typeof line.sentence !== 'string' || line.sentence.length > 8192) return
    if (task.state === 'starting') this.ready(task)
    task.draft = line.sentence.trim()
    this.timers.clearTimeout(task.quiet)
    if (line.partial === false && task.draft) {
      if (task.final.length >= 32) { this.end(task, 'error'); return }
      if (line.is_final !== true || task.final[task.final.length - 1] !== task.draft) task.final.push(task.draft)
      task.draft = ''
      if(task.state === 'listening' && line.is_final !== true)
        task.quiet = this.timers.setTimeout(() => this.finish(task.id), 1600)
    }
    const preview = [...task.final, task.draft].filter(Boolean).join(' ')
    if (preview.length > 8192) { this.end(task, 'error'); return }
    if (line.is_final === true) this.end(task, preview ? 'done' : 'empty', preview)
    else this.emit(task, task.state, preview)
  }
  finish(id) {
    const task = this.current
    if (!task || task.id !== id) return
    if (task.state === 'connecting' || task.state === 'starting') {
      this.end(task, 'cancelled')
      return
    }
    if (task.state !== 'listening') return
    this.timers.clearTimeout(task.quiet)
    task.state = 'stopping'
    this.emit(task, 'stopping')
    this.deadline(task, 3500)
    try { this.stop(task) } catch (_) { this.end(task, 'error') }
  }
  cancel(id) {
    if (this.current && (!id || this.current.id === id)) this.end(this.current, 'cancelled')
  }
  stop(task) {
    if (task.stopped) return
    task.stopped = true
    task.proxy.sendCommand('stopSpeech', { saveAudioFileName: 'fromIMIndexStop', speechType: kind }, () => {})
  }
  deadline(task, ms) {
    this.timers.clearTimeout(task.timer)
    task.timer = this.timers.setTimeout(() => {
      const text = task.state === 'stopping' ? task.final.join(' ') : ''
      this.end(task, text ? 'done' : 'timeout', text)
    }, ms)
  }
  emit(task, state, text = '') { this.publish({ id: task.id, editor: task.editor, state, text }) }
  end(task, state, text = '') {
    if (this.current !== task) return
    this.current = null
    this.timers.clearTimeout(task.timer)
    this.timers.clearTimeout(task.quiet)
    if (task.proxy) {
      const proxy = task.proxy
      try { if (task.state !== 'connecting') this.stop(task) } catch (_) {}
      for (const token of task.tokens) {
        try { proxy.off(token) } catch (_) {}
      }
      try { proxy.onConnected = null; proxy.onDisconnected = null; proxy.disconnect() } catch (_) {}
    }
    this.emit(task, state, text)
  }
}

export async function newVoiceProxy() {
  const builtin = '$service_proxy'
  const module = await import(/* @vite-ignore */ builtin)
  return new module.default()
}
