<script setup lang="ts">
import { computed, ref, watchEffect } from 'vue'
import { CAMERA_MIME } from '@/dragdrop'
import { LiveStream, type LiveStatus, type StreamKind } from '@/live/live_stream'
import { useEngineStore } from '@/stores/engine'

// 영상 한 칸 (libs/ui_common/video_widget.cpp).
// 카메라가 배정되어 있고 멈춤 상태가 아니면 이 칸이 화면에 있는 동안 라이브 스트림을 하나 연다.
// 격자는 보이는 페이지의 칸만 만들므로, 보이지 않는 채널은 연결도 디코드도 하지 않는다.
const props = defineProps<{
  cameraId: string
  name: string
  paused: boolean
  selected: boolean
  stream: StreamKind
}>()

const emit = defineEmits<{
  select: []
  toggleMaximize: []
  menu: [event: MouseEvent]
  dropCamera: [cameraId: string]
}>()

const dropHighlight = ref(false)

const engine = useEngineStore()
const canvas = ref<HTMLCanvasElement>()
const liveStatus = ref<LiveStatus | null>(null) // 스트림을 열지 않은 동안은 null

// 카메라, 메인/서브, 멈춤, 엔진 접속 중 하나라도 바뀌면 스트림을 닫고 조건이 맞을 때 새로 연다.
watchEffect((onCleanup) => {
  const target = canvas.value
  if (!target || !props.cameraId || props.paused || engine.state !== 'connected') {
    liveStatus.value = null
    return
  }
  liveStatus.value = { state: 'connecting', detail: '' }
  const stream = new LiveStream(target, props.cameraId, props.stream, (status) => {
    liveStatus.value = status
  })
  onCleanup(() => stream.close())
})

const playing = computed(() => liveStatus.value?.state === 'playing')

// 영상이 없을 때 가운데에 쓰는 글자: 카메라 이름, 없으면 "No Signal".
const centerText = computed(() => {
  const text = props.name || 'No Signal'
  return props.paused ? `${text} - Stopped` : text
})

// 그 아래에 쓰는 연결 상태.
const stateText = computed(() => {
  const status = liveStatus.value
  if (!status || status.state === 'playing') {
    return ''
  }
  if (status.state === 'unsupported') {
    return status.detail
  }
  const label = status.state === 'reconnecting' ? 'Reconnecting…' : 'Connecting…'
  return status.detail ? `${label} (${status.detail})` : label
})

function acceptsDrag(event: DragEvent): boolean {
  return event.dataTransfer?.types.includes(CAMERA_MIME) ?? false
}

function onDragStart(event: DragEvent) {
  if (!props.cameraId || !event.dataTransfer) {
    event.preventDefault()
    return
  }
  event.dataTransfer.setData(CAMERA_MIME, props.cameraId)
  event.dataTransfer.effectAllowed = 'move'
}

function onDragOver(event: DragEvent) {
  if (!acceptsDrag(event)) {
    return
  }
  event.preventDefault()
  dropHighlight.value = true
}

function onDrop(event: DragEvent) {
  dropHighlight.value = false
  const cameraId = event.dataTransfer?.getData(CAMERA_MIME)
  if (cameraId) {
    event.preventDefault()
    emit('dropCamera', cameraId)
  }
}
</script>

<template>
  <div
    class="video-cell"
    :class="{ selected, 'drop-highlight': dropHighlight }"
    :draggable="cameraId !== ''"
    @click="emit('select')"
    @dblclick="emit('toggleMaximize')"
    @contextmenu.prevent="emit('menu', $event)"
    @dragstart="onDragStart"
    @dragover="onDragOver"
    @dragleave="dropHighlight = false"
    @drop="onDrop"
  >
    <canvas v-show="playing" ref="canvas"></canvas>
    <span v-show="!playing" class="center-text">
      {{ centerText }}
      <small v-if="stateText">{{ stateText }}</small>
    </span>
    <span v-if="name" class="name-label">{{ name }}</span>
  </div>
</template>

<style scoped>
.video-cell {
  position: relative;
  min-width: 0;
  min-height: 0;
  overflow: hidden;
  background: black;
  border: 1px solid #3c3c3c;
}

/* 글자가 끌어 놓기 이벤트를 가로채지 않게 한다. */
.video-cell > * {
  pointer-events: none;
}

canvas {
  position: absolute;
  inset: 0;
  width: 100%;
  height: 100%;
  object-fit: contain; /* 비율을 지키고 남는 곳은 검게 둔다 */
}

.center-text {
  position: absolute;
  inset: 0;
  display: flex;
  flex-direction: column;
  align-items: center;
  justify-content: center;
  gap: 6px;
  padding: 0 8px;
  color: #505050;
  font: 16px Arial, sans-serif;
  text-align: center;
}

.center-text small {
  font-size: 12px;
}

.name-label {
  position: absolute;
  top: 5px;
  left: 5px;
  padding: 4px;
  background: rgba(0, 0, 0, 0.59);
  color: white;
  font: bold 13px Arial, sans-serif;
}

.video-cell.selected::after,
.video-cell.drop-highlight::after {
  content: '';
  position: absolute;
  inset: 0;
  pointer-events: none;
}

.video-cell.selected::after {
  border: 3px solid var(--select-frame);
}

.video-cell.drop-highlight::after {
  border: 3px dashed var(--accent);
  background: rgba(77, 166, 255, 0.16);
}
</style>
