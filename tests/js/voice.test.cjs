const test = require('node:test')
const assert = require('node:assert/strict')
const vm = require('node:vm')
const fs = require('node:fs')
const source = fs.readFileSync('src/launcher/voice.js','utf8')
  .replace('export class VoiceInput','globalThis.VoiceInput = class VoiceInput')
  .replace('export async function','async function')

function fixture() {
  const timers = new Map(), events = [], commands = [], signals = new Map()
  const proxy = {
    connect(url) { assert.equal(url, 'falcon://8001670668055425/record-service'); this.onConnected() },
    disconnect() { this.closed = true },
    on(name, callback) { signals.set(name,callback); return name },
    off(token) { signals.delete(token) },
    sendCommand(name, args, callback) { commands.push([name,args]); callback(true) }
  }
  const { VoiceInput } = vm.runInNewContext(source + '\n({VoiceInput})', {})
  const voice = new VoiceInput(async () => proxy, value => events.push(value), {
    setTimeout(fn,ms) { timers.set(ms,fn); return ms },
    clearTimeout(ms) { timers.delete(ms) }
  })
  return { voice, proxy, timers, events, commands, signals }
}
const speech = (sentence, partial, is_final) => JSON.stringify({result:[{st:{sentence,partial,is_final}}]})

test('voice starts once, previews partial text and commits final segments once', async () => {
  const f=fixture()
  await f.voice.start('one','editor-a')
  assert.equal(f.events.at(-1).state,'listening')
  const result=f.signals.get('shortAsrResultChanged')
  result(speech('小',true,false))
  assert.equal(f.events.at(-1).text,'小')
  result(speech('小猫',false,false))
  result(speech('你好',false,true))
  result(speech('迟到',false,true))
  assert.deepEqual(f.events.filter(e=>e.state==='done').map(e=>e.text),['小猫 你好'])
  assert.deepEqual(f.commands.map(c=>c[0]),['startSpeech','stopSpeech'])
  assert.equal(f.timers.size,0)
  assert.equal(f.signals.size,0)
  assert.equal(f.proxy.closed,true)
})

test('voice ends manually, handles empty results and ignores another request ID', async () => {
  const f=fixture()
  await f.voice.start('two','editor-b')
  f.voice.finish('old')
  assert.equal(f.events.at(-1).state,'listening')
  f.voice.finish('two')
  assert.equal(f.events.at(-1).state,'stopping')
  f.signals.get('shortAsrResultChanged')(speech('',false,true))
  assert.equal(f.events.at(-1).state,'empty')
  assert.deepEqual(f.commands.map(c=>c[0]),['startSpeech','stopSpeech'])
})

test('cancellation, connection failure and timeout cannot write into the editor', async () => {
  for (const state of ['cancelled','unavailable','timeout']) {
    const f=fixture()
    await f.voice.start('three','editor-c')
    const result=f.signals.get('shortAsrResultChanged')
    result(speech('尚未提交',true,false))
    if(state==='cancelled')f.voice.cancel('three')
    if(state==='unavailable')f.proxy.onDisconnected()
    if(state==='timeout')f.timers.get(45000)()
    result(speech('过期结果',false,true))
    assert.equal(f.events.at(-1).state,state)
    assert.equal(f.events.at(-1).text,'')
    assert.equal(f.proxy.closed,true)
  }
})
