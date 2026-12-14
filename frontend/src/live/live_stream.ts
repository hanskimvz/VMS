import { liveSocketUrl } from '@/api/engine'
import { codecString, isDecodableCodec } from './codec'
import { parseMediaFrame, type MediaFrame, type MediaMessage } from './media_frame'

// 라이브 스트림 하나: 미디어 WebSocket → WebCodecs 디코더 → canvas.
// VMS.exe 의 MediaStream + 릴레이 모드 StreamReceiver 에 해당한다.
// 만들면 바로 붙고, 끊기면 2초 뒤에 스스로 다시 붙는다. 다 쓰면 close() 를 부른다.

export type LiveState =
  | 'connecting' // 엔진 또는 카메라에 붙는 중
  | 'playing' // 화면에 그림이 나오고 있다
  | 'reconnecting' // 나오다가 끊겨서 다시 붙는 중
  | 'unsupported' // 이 브라우저가 디코드하지 못한다. 다시 시도하지 않는다

export interface LiveStatus {
  state: LiveState
  detail: string // 사용자에게 보일 사유. 없으면 빈 문자열
}

export type StreamKind = 'main' | 'sub'

const RETRY_MS = 2000
// 디코더에 이만큼 쌓이면 밀린 것이다. 다음 키프레임까지 버려서 지연이 늘지 않게 한다.
const MAX_DECODE_QUEUE = 30

export class LiveStream {
  private socket: WebSocket | undefined
  private decoder: VideoDecoder | undefined
  private retryTimer: number | undefined
  private closed = false

  private videoTrack = -1
  private codec = '' // info 메시지의 코덱 이름
  private configured = '' // 디코더에 설정한 코덱 문자열
  private waitKeyframe = true
  private catchUpPts = -1 // 따라잡기 프레임 중 마지막 것의 pts. 그 앞의 그림은 그리지 않는다

  private pendingFrame: VideoFrame | undefined
  private paintRequest = 0
  private hadPicture = false
  private status: LiveStatus = { state: 'connecting', detail: '' }

  constructor(
    private readonly canvas: HTMLCanvasElement,
    private readonly cameraId: string,
    private readonly kind: StreamKind,
    private readonly onStatus: (status: LiveStatus) => void,
  ) {
    if (typeof VideoDecoder === 'undefined') {
      // WebCodecs 는 HTTPS 나 localhost 에서만 쓸 수 있다.
      this.setStatus('unsupported', 'This browser cannot decode video here (HTTPS or localhost is required)')
      return
    }
    this.setStatus('connecting')
    this.open()
  }

  close() {
    this.closed = true
    window.clearTimeout(this.retryTimer)
    cancelAnimationFrame(this.paintRequest)
    this.pendingFrame?.close()
    this.pendingFrame = undefined
    this.closeSocket()
    this.closeDecoder()
  }

  // ---- 연결 ----

  private open() {
    const url = liveSocketUrl(this.cameraId, this.kind)
    if (!url) {
      this.scheduleRetry() // 엔진에 아직 로그인하지 못했다
      return
    }
    const socket = new WebSocket(url)
    socket.binaryType = 'arraybuffer'
    this.socket = socket
    this.videoTrack = -1
    this.waitKeyframe = true
    this.catchUpPts = -1

    socket.addEventListener('message', (event) => {
      if (this.socket !== socket) {
        return
      }
      if (typeof event.data === 'string') {
        this.onText(event.data)
      } else {
        const frame = parseMediaFrame(event.data as ArrayBuffer)
        if (frame && frame.track === this.videoTrack) {
          this.onVideoFrame(frame)
        }
      }
    })

    socket.addEventListener('close', () => {
      if (this.socket !== socket) {
        return
      }
      this.socket = undefined
      this.closeDecoder()
      if (this.status.state !== 'unsupported') {
        this.setStatus(this.hadPicture ? 'reconnecting' : 'connecting', this.status.detail)
        this.scheduleRetry()
      }
    })
  }

  private scheduleRetry() {
    if (this.closed) {
      return
    }
    window.clearTimeout(this.retryTimer)
    this.retryTimer = window.setTimeout(() => this.open(), RETRY_MS)
  }

  private closeSocket() {
    const socket = this.socket
    this.socket = undefined
    socket?.close()
  }

  private onText(text: string) {
    let message: MediaMessage
    try {
      message = JSON.parse(text) as MediaMessage
    } catch {
      return
    }

    if (message.type === 'info') {
      // 연결 직후, 그리고 코덱이나 해상도가 바뀔 때 온다. 디코더는 다음 키프레임에서 다시 설정한다.
      const video = message.tracks.find((track) => track.kind === 'video')
      this.videoTrack = video?.index ?? -1
      this.codec = video?.codec ?? ''
      this.waitKeyframe = true
      if (video && !isDecodableCodec(video.codec)) {
        this.giveUp(`Codec ${video.codec} is not supported in the browser`)
      }
    } else if (message.type === 'stream.state') {
      // streaming 은 실제로 그림이 그려질 때 playing 으로 바꾼다.
      if (message.state === 'reconnecting') {
        this.setStatus('reconnecting', message.error)
      } else if (message.state === 'connecting') {
        this.setStatus('connecting', message.error)
      }
    } else if (message.type === 'error') {
      // 엔진이 곧 연결을 닫는다. 사유만 남기고 close 에서 다시 시도한다.
      this.setStatus(this.status.state, message.message)
    }
  }

  // ---- 디코드 ----

  private onVideoFrame(frame: MediaFrame) {
    if (frame.discontinuity) {
      this.waitKeyframe = true
    }
    if (frame.catchUp) {
      this.catchUpPts = frame.pts
    } else if ((this.decoder?.decodeQueueSize ?? 0) > MAX_DECODE_QUEUE) {
      this.waitKeyframe = true
    }

    if (this.waitKeyframe) {
      if (!frame.keyframe || !this.configure(frame.payload)) {
        return
      }
      this.waitKeyframe = false
    }

    try {
      this.decoder?.decode(
        new EncodedVideoChunk({
          type: frame.keyframe ? 'key' : 'delta',
          timestamp: frame.pts,
          data: frame.payload,
        }),
      )
    } catch {
      this.waitKeyframe = true
    }
  }

  // 키프레임에서 코덱 문자열을 읽어 디코더를 (다시) 설정한다. 설명 데이터 없이 설정하면 Annex B 입력으로 받는다.
  private configure(keyframe: Uint8Array): boolean {
    const codec = codecString(this.codec, keyframe)
    if (!codec) {
      return false
    }
    if (!this.decoder || this.decoder.state === 'closed') {
      this.decoder = new VideoDecoder({
        output: (frame) => this.onDecoded(frame),
        error: (error) => this.onDecoderError(error),
      })
    } else {
      this.decoder.reset()
    }
    try {
      this.decoder.configure({ codec, optimizeForLatency: true })
    } catch {
      this.giveUp(`Codec ${codec} is not supported in the browser`)
      return false
    }
    this.configured = codec
    return true
  }

  private onDecoderError(error: DOMException) {
    if (this.closed) {
      return
    }
    if (error.name === 'NotSupportedError') {
      this.giveUp(`Codec ${this.configured} is not supported in the browser`)
      return
    }
    // 깨진 프레임 등. 디코더는 닫힌 상태이므로 다음 키프레임에서 새로 만든다.
    console.warn(`live ${this.cameraId}/${this.kind}: decoder error:`, error.message)
    this.waitKeyframe = true
  }

  private closeDecoder() {
    if (this.decoder && this.decoder.state !== 'closed') {
      this.decoder.close()
    }
    this.decoder = undefined
    this.waitKeyframe = true
  }

  // 디코드하지 못하는 스트림이다. 연결을 닫고 다시 시도하지 않는다.
  private giveUp(detail: string) {
    this.setStatus('unsupported', detail)
    window.clearTimeout(this.retryTimer)
    this.closeSocket()
    this.closeDecoder()
  }

  // ---- 그리기 ----

  private onDecoded(frame: VideoFrame) {
    // 따라잡기 구간은 마지막 그림만 그린다.
    if (this.closed || frame.timestamp < this.catchUpPts) {
      frame.close()
      return
    }
    // 화면 갱신 한 번에 한 장만 그린다. 그 사이에 온 그림은 최신 것만 남긴다.
    this.pendingFrame?.close()
    this.pendingFrame = frame
    if (!this.paintRequest) {
      this.paintRequest = requestAnimationFrame(() => this.paint())
    }
  }

  private paint() {
    this.paintRequest = 0
    const frame = this.pendingFrame
    this.pendingFrame = undefined
    if (!frame) {
      return
    }
    if (this.canvas.width !== frame.displayWidth || this.canvas.height !== frame.displayHeight) {
      this.canvas.width = frame.displayWidth
      this.canvas.height = frame.displayHeight
    }
    this.canvas.getContext('2d')?.drawImage(frame, 0, 0, this.canvas.width, this.canvas.height)
    frame.close() // 닫지 않으면 디코더의 프레임 버퍼가 금방 찬다
    this.hadPicture = true
    if (this.status.state !== 'playing' && this.socket) {
      this.setStatus('playing')
    }
  }

  private setStatus(state: LiveState, detail = '') {
    if (this.closed || (this.status.state === state && this.status.detail === detail)) {
      return
    }
    this.status = { state, detail }
    this.onStatus(this.status)
  }
}
