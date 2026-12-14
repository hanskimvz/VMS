<script setup lang="ts">
import { computed, onMounted, onUnmounted, ref } from 'vue'
import { useRouter } from 'vue-router'
import VideoCell from './VideoCell.vue'
import { useLiveStore } from '@/stores/live'

// 라이브 영상 격자 (apps/vms/video_grid.cpp): 레이아웃, 페이지 넘김, 칸 선택/확대, 끌어 놓기.
const live = useLiveStore()
const router = useRouter()

const root = ref<HTMLElement>()
const edgeDirection = ref(0) // -1: 왼쪽 가장자리, 1: 오른쪽 가장자리, 0: 그 외

const cells = computed(() => {
  const slots = live.isMaximized
    ? [live.maximizedSlot]
    : Array.from({ length: live.layout }, (_, index) => live.pageBase + index)

  return slots.map((slot) => {
    const assignment = live.assignmentAt(slot)
    return {
      slot,
      cameraId: assignment?.cameraId ?? '',
      name: assignment ? live.cameraName(assignment.cameraId) : '',
      paused: assignment?.paused ?? false,
    }
  })
})

// 한 칸만 크게 볼 때는 메인 스트림, 여러 칸일 때는 서브 스트림 (MainWindow::shouldUseSubStream).
const streamKind = computed(() => (live.isMaximized || live.layout === 1 ? 'main' : 'sub'))

const layoutClass = computed(() => `layout-${live.isMaximized ? 1 : live.layout}`)

const pageLabel = computed(() => {
  const first = live.pageBase + 1
  const last = live.pageBase + live.layout
  const range = first === last ? `CH ${first}` : `CH ${first}–${last}`
  return `${range}  ·  ${live.page + 1} / ${live.pageCount}`
})

// 가장자리 영역(폭의 1/8, 최소 70px)에 커서가 있고 넘길 페이지가 있을 때만 화살표를 보여 준다.
function onMouseMove(event: MouseEvent) {
  const rect = root.value?.getBoundingClientRect()
  if (!rect || live.isMaximized) {
    edgeDirection.value = 0
    return
  }
  const x = event.clientX - rect.left
  const zone = Math.max(70, rect.width / 8)
  if (x < zone && live.page > 0) {
    edgeDirection.value = -1
  } else if (x >= rect.width - zone && live.page < live.pageCount - 1) {
    edgeDirection.value = 1
  } else {
    edgeDirection.value = 0
  }
}

function flipPage(delta: number) {
  live.setPage(live.page + delta)
  if (live.page === 0 || live.page === live.pageCount - 1) {
    edgeDirection.value = 0
  }
}

// ---- 칸의 오른쪽 버튼 메뉴 (MainWindow::onLiveContextMenu) ----

const menu = ref<{ x: number; y: number; cameraId: string; paused: boolean } | null>(null)

function openMenu(event: MouseEvent, cell: { slot: number; cameraId: string; paused: boolean }) {
  live.selectedSlot = cell.slot
  if (!cell.cameraId) {
    menu.value = null // 빈 칸에는 아직 보여 줄 항목이 없다
    return
  }
  menu.value = { x: event.clientX, y: event.clientY, cameraId: cell.cameraId, paused: cell.paused }
}

function runMenu(action: 'play' | 'stop' | 'playback' | 'remove') {
  const target = menu.value
  menu.value = null
  if (!target) {
    return
  }
  if (action === 'play') {
    live.setPaused(target.cameraId, false)
  } else if (action === 'stop') {
    live.setPaused(target.cameraId, true)
  } else if (action === 'playback') {
    router.push('/playback')
  } else {
    live.removeCamera(target.cameraId)
  }
}

function closeMenu() {
  menu.value = null
}

function onKeyDown(event: KeyboardEvent) {
  if (event.key === 'Escape') {
    closeMenu()
  }
}

onMounted(() => {
  window.addEventListener('pointerdown', closeMenu)
  window.addEventListener('keydown', onKeyDown)
})

onUnmounted(() => {
  window.removeEventListener('pointerdown', closeMenu)
  window.removeEventListener('keydown', onKeyDown)
})
</script>

<template>
  <div
    ref="root"
    class="video-grid"
    :class="layoutClass"
    tabindex="0"
    @mousemove="onMouseMove"
    @mouseleave="edgeDirection = 0"
    @keydown.page-up.prevent="flipPage(-1)"
    @keydown.page-down.prevent="flipPage(1)"
  >
    <VideoCell
      v-for="cell in cells"
      :key="cell.slot"
      :camera-id="cell.cameraId"
      :name="cell.name"
      :paused="cell.paused"
      :selected="cell.slot === live.selectedSlot"
      :stream="streamKind"
      @select="live.selectedSlot = cell.slot"
      @toggle-maximize="live.toggleMaximize(cell.slot)"
      @menu="openMenu($event, cell)"
      @drop-camera="live.assignCamera($event, cell.slot)"
    />

    <button
      v-show="edgeDirection < 0"
      class="page-arrow prev"
      title="Previous channels (PgUp)"
      @click="flipPage(-1)"
    >
      ◀
    </button>
    <button
      v-show="edgeDirection > 0"
      class="page-arrow next"
      title="Next channels (PgDown)"
      @click="flipPage(1)"
    >
      ▶
    </button>
    <div v-show="edgeDirection !== 0" class="page-label">{{ pageLabel }}</div>

    <ul
      v-if="menu"
      class="context-menu"
      :style="{ left: `${menu.x}px`, top: `${menu.y}px` }"
      @pointerdown.stop
      @contextmenu.prevent
    >
      <li :class="{ disabled: !menu.paused }" @click="runMenu('play')">Play</li>
      <li :class="{ disabled: menu.paused }" @click="runMenu('stop')">Stop</li>
      <li class="separator"></li>
      <li @click="runMenu('playback')">Playback</li>
      <li class="separator"></li>
      <li @click="runMenu('remove')">Remove from View</li>
    </ul>
  </div>
</template>

<style scoped>
.video-grid {
  position: relative;
  flex: 1;
  min-height: 0;
  display: grid;
  gap: 2px;
  padding: 2px;
  background: var(--window);
  outline: none;
}

.layout-1 {
  grid-template: 1fr / 1fr;
}

.layout-4 {
  grid-template: repeat(2, 1fr) / repeat(2, 1fr);
}

.layout-9 {
  grid-template: repeat(3, 1fr) / repeat(3, 1fr);
}

.layout-16,
.layout-8 {
  grid-template: repeat(4, 1fr) / repeat(4, 1fr);
}

/* 1+7: 큰 칸 하나(3x3) + 오른쪽 3칸 + 아래 4칸
   [M M M S]
   [M M M S]
   [M M M S]
   [S S S S] */
.layout-8 > :nth-child(1) {
  grid-area: 1 / 1 / 4 / 4;
}
.layout-8 > :nth-child(2) {
  grid-area: 1 / 4;
}
.layout-8 > :nth-child(3) {
  grid-area: 2 / 4;
}
.layout-8 > :nth-child(4) {
  grid-area: 3 / 4;
}
.layout-8 > :nth-child(5) {
  grid-area: 4 / 1;
}
.layout-8 > :nth-child(6) {
  grid-area: 4 / 2;
}
.layout-8 > :nth-child(7) {
  grid-area: 4 / 3;
}
.layout-8 > :nth-child(8) {
  grid-area: 4 / 4;
}

.page-arrow {
  position: absolute;
  top: calc(50% - 48px);
  width: 44px;
  height: 96px;
  border: 1px solid rgba(255, 255, 255, 0.43);
  border-radius: 8px;
  background: rgba(0, 0, 0, 0.59);
  color: white;
  font-size: 20px;
  cursor: pointer;
}

.page-arrow:hover {
  border-color: var(--accent);
  background: rgba(9, 71, 113, 0.9);
}

.page-arrow.prev {
  left: 10px;
}

.page-arrow.next {
  right: 10px;
}

.page-label {
  position: absolute;
  bottom: 10px;
  left: 50%;
  transform: translateX(-50%);
  padding: 3px 12px;
  border-radius: 10px;
  background: rgba(0, 0, 0, 0.59);
  color: white;
  white-space: pre;
  pointer-events: none;
}

.context-menu {
  position: fixed;
  z-index: 100;
  min-width: 150px;
  margin: 0;
  padding: 2px 0;
  list-style: none;
  background: var(--menu);
  border: 1px solid var(--menu-border);
  color: var(--text-dim);
}

.context-menu li {
  padding: 5px 24px;
}

.context-menu li:hover {
  background: var(--selection);
}

.context-menu li.disabled {
  color: #6d6d6d;
  pointer-events: none;
}

.context-menu li.separator {
  height: 1px;
  margin: 4px 10px;
  padding: 0;
  background: var(--menu-border);
}
</style>
