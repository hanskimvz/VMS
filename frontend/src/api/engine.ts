import type { EngineEvent, LoginResponse } from './types'

// 엔진 접속 (libs/engine_client/engine_client.cpp 의 웹 버전).
// 로그인 → 이벤트 WebSocket 순서로 붙고, 끊기면 2초 뒤에 처음부터 다시 한다.
// 다시 붙어도 놓친 이벤트는 오지 않으므로, onConnected 를 받은 쪽이 상태를 새로 읽어야 한다.

export type EngineState = 'connecting' | 'connected' | 'disconnected'

export class ApiError extends Error {
  constructor(
    public httpStatus: number,
    public code: string,
    message: string,
  ) {
    super(message)
  }
}

interface EngineHandlers {
  onState: (state: EngineState) => void
  onConnected: () => void
  onEvent: (event: EngineEvent) => void
}

const API_BASE = '/api/v1'
const RETRY_MS = 2000
// 지금 화면이 쓰는 이벤트만 받는다. 종류가 늘면 여기에 더한다.
const TOPICS = ['camera.*']

let handlers: EngineHandlers | undefined
let token = ''
let socket: WebSocket | undefined
let retryTimer: number | undefined
let everConnected = false

async function send<T>(method: string, path: string, body?: unknown): Promise<T> {
  const headers: Record<string, string> = {}
  if (token) {
    headers.Authorization = `Bearer ${token}`
  }
  if (body !== undefined) {
    headers['Content-Type'] = 'application/json'
  }

  let response: Response
  try {
    response = await fetch(API_BASE + path, {
      method,
      headers,
      body: body === undefined ? undefined : JSON.stringify(body),
    })
  } catch {
    throw new ApiError(0, 'network_error', 'Cannot reach the engine')
  }

  const text = await response.text()
  let json: unknown
  try {
    json = text ? JSON.parse(text) : undefined
  } catch {
    json = undefined
  }

  if (!response.ok) {
    // 오류는 항상 {"error":{"code","message"}} 로 온다. 개발 서버 프록시가 만든 502 등은 본문이 없다.
    const error = (json as { error?: { code?: string; message?: string } } | undefined)?.error
    throw new ApiError(
      response.status,
      error?.code ?? 'http_error',
      error?.message ?? `HTTP ${response.status}`,
    )
  }
  return json as T
}

export function apiGet<T>(path: string): Promise<T> {
  return send<T>('GET', path)
}

function socketUrl(path: string, query: Record<string, string>): string {
  const scheme = location.protocol === 'https:' ? 'wss' : 'ws'
  const params = new URLSearchParams({ ...query, token })
  return `${scheme}://${location.host}${API_BASE}${path}?${params}`
}

// 라이브 미디어 채널의 주소. 스트림 하나에 연결 하나를 쓴다. 아직 로그인하지 못했으면 빈 문자열.
export function liveSocketUrl(cameraId: string, stream: 'main' | 'sub'): string {
  return token ? socketUrl(`/ws/live/${encodeURIComponent(cameraId)}`, { stream }) : ''
}

function scheduleRetry() {
  window.clearTimeout(retryTimer)
  retryTimer = window.setTimeout(connect, RETRY_MS)
}

function onLost() {
  socket = undefined
  token = ''
  // 한 번도 붙지 못했으면 "연결 안 됨", 붙었다가 끊겼으면 "다시 연결 중"으로 보인다 (VMS.exe 와 같다).
  handlers?.onState(everConnected ? 'connecting' : 'disconnected')
  scheduleRetry()
}

async function connect() {
  try {
    // 빈 본문 로그인: 엔진이 인증을 요구하지 않는 동안에는 관리자 토큰이 온다.
    token = ''
    const login = await send<LoginResponse>('POST', '/auth/login')
    token = login.token
  } catch {
    onLost()
    return
  }

  const ws = new WebSocket(socketUrl('/ws/events', {}))
  socket = ws

  ws.addEventListener('open', () => {
    ws.send(JSON.stringify({ type: 'subscribe', topics: TOPICS }))
    everConnected = true
    handlers?.onState('connected')
    handlers?.onConnected()
  })

  ws.addEventListener('message', (message) => {
    if (typeof message.data !== 'string') {
      return
    }
    try {
      handlers?.onEvent(JSON.parse(message.data) as EngineEvent)
    } catch {
      // JSON 이 아닌 메시지는 무시한다.
    }
  })

  // 접속 실패도 close 로 끝난다. 이미 다른 소켓으로 바뀌었으면 옛 소켓의 close 는 무시한다.
  ws.addEventListener('close', () => {
    if (socket === ws) {
      onLost()
    }
  })
}

// 앱 시작 때 한 번 부른다.
export function startEngine(engineHandlers: EngineHandlers) {
  if (handlers) {
    return
  }
  handlers = engineHandlers
  handlers.onState('connecting')
  void connect()
}
