// 미디어 채널의 형식 (doc/engine-architecture.md 6.6, 엔진 쪽 정의는 libs/model/media_frame.h).
// 형식을 바꿀 때는 그 둘과 이 파일을 함께 바꾼다.

export interface MediaTrack {
  index: number
  kind: 'video' | 'audio'
  codec: string // FFmpeg 코덱 이름: h264, hevc, mjpeg, aac, pcm_mulaw, ...
  extradata: string
  width?: number
  height?: number
  sampleRate?: number
  channels?: number
}

// 서버가 보내는 텍스트 메시지
export type MediaMessage =
  | { type: 'info'; tracks: MediaTrack[] }
  | { type: 'stream.state'; state: 'connecting' | 'streaming' | 'reconnecting'; error: string }
  | { type: 'error'; code: string; message: string }

export const FRAME_HEADER_SIZE = 24
const FRAME_VERSION = 1

const FLAG_KEYFRAME = 0x01
const FLAG_DISCONTINUITY = 0x02
const FLAG_CATCH_UP = 0x04

export interface MediaFrame {
  track: number
  keyframe: boolean
  discontinuity: boolean // 앞 패킷과 이어지지 않는다. 디코더를 비우고 이 프레임부터 시작한다
  catchUp: boolean // 연결 직후에 오는 보관 GOP
  sequence: number
  pts: number // 마이크로초
  wallClock: number // UTC 밀리초
  payload: Uint8Array // 압축된 프레임 하나 (H.264/H.265 는 Annex B)
}

// 바이너리 메시지 하나를 읽는다. 형식이 맞지 않으면 null.
export function parseMediaFrame(buffer: ArrayBuffer): MediaFrame | null {
  if (buffer.byteLength < FRAME_HEADER_SIZE) {
    return null
  }
  const view = new DataView(buffer)
  if (view.getUint8(0) !== FRAME_VERSION) {
    return null
  }
  const flags = view.getUint8(2)
  return {
    track: view.getUint8(1),
    keyframe: (flags & FLAG_KEYFRAME) !== 0,
    discontinuity: (flags & FLAG_DISCONTINUITY) !== 0,
    catchUp: (flags & FLAG_CATCH_UP) !== 0,
    sequence: view.getUint32(4, true),
    // 64비트 값이지만 마이크로초·밀리초 범위에서는 number 로 정확히 담긴다.
    pts: Number(view.getBigInt64(8, true)),
    wallClock: Number(view.getBigInt64(16, true)),
    payload: new Uint8Array(buffer, FRAME_HEADER_SIZE),
  }
}
