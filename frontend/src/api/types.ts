// 엔진 API 의 JSON 형태. 엔진 쪽 정의는 libs/model/api_json.cpp (ApiJson) 이고, 바꿀 때는 둘을 함께 바꾼다.

export type CameraStatus = 'offline' | 'online' | 'connecting' | 'error'

export interface StreamState {
  state: 'unknown' | 'ok' | 'failed'
  error: string
}

export interface Camera {
  id: string
  name: string
  type: string
  manufacturer: string
  model: string
  serialNumber: string
  firmwareVersion: string
  status: CameraStatus
  mainStream: StreamState
  subStream: StreamState
  recording: boolean
  lastSeen: string | null

  // 접속 정보는 관리자에게만 온다.
  ip?: string
  port?: number
  onvifPath?: string
  username?: string
  hasPassword?: boolean
  rtspUrl?: string
  rtspUrlSub?: string
}

// camera.status 이벤트의 data
export type CameraStatusUpdate = Pick<Camera, 'id' | 'status' | 'mainStream' | 'subStream' | 'recording'>

export interface ListBody<T> {
  items: T[]
  nextCursor: string | null
}

export interface LoginResponse {
  token: string
  expiresAt: string
}

// 이벤트 WebSocket 으로 오는 메시지 한 건
export interface EngineEvent {
  type: string
  time: string
  data: unknown
}
