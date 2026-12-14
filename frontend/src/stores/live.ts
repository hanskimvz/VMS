import { computed, ref } from 'vue'
import { defineStore } from 'pinia'
import { useEngineStore } from './engine'

// 라이브 화면의 상태. apps/vms/video_grid.cpp 의 모델을 그대로 따른다:
// 논리 채널 칸이 16개 있고, 레이아웃(1/4/8/9/16)은 그중 한 페이지를 보여 준다.
//   slot = page * cellCount + 화면상의 칸 번호

export const MAX_CHANNELS = 16
export const LAYOUTS = [1, 4, 8, 9, 16] as const
export type LayoutCells = (typeof LAYOUTS)[number]

export interface SlotAssignment {
  cameraId: string
  slot: number
  paused: boolean
}

function clamp(value: number, low: number, high: number): number {
  return Math.min(Math.max(value, low), high)
}

export const useLiveStore = defineStore('live', () => {
  const selectedCameraId = ref('')

  const layout = ref<LayoutCells>(4)
  const page = ref(0)
  const selectedSlot = ref(-1)
  const maximizedSlot = ref(-1)
  const assignments = ref<SlotAssignment[]>([])

  const pageBase = computed(() => page.value * layout.value)

  // 9분할처럼 16이 칸 수로 나누어떨어지지 않으면 마지막 페이지에 빈 칸이 남는다.
  // 그 칸에 배정된 카메라가 있으면 다른 레이아웃에서도 닿을 수 있게 페이지를 늘린다.
  const pageCount = computed(() => {
    let needed = MAX_CHANNELS
    for (const item of assignments.value) {
      needed = Math.max(needed, item.slot + 1)
    }
    return Math.ceil(needed / layout.value)
  })

  const isMaximized = computed(() => maximizedSlot.value >= 0)

  // 칸에 쓸 카메라 이름. 목록은 엔진 저장소가 갖고 있다.
  function cameraName(id: string): string {
    return useEngineStore().cameraById(id)?.name ?? ''
  }

  function assignmentAt(slot: number): SlotAssignment | undefined {
    return assignments.value.find((item) => item.slot === slot)
  }

  function setPage(next: number) {
    if (isMaximized.value) {
      return
    }
    page.value = clamp(next, 0, pageCount.value - 1)
  }

  function showSlot(slot: number) {
    if (slot >= 0) {
      setPage(Math.floor(slot / layout.value))
    }
  }

  function setLayout(cells: LayoutCells) {
    if (layout.value === cells && !isMaximized.value) {
      return
    }
    // 선택한 칸이 보이는 페이지에 있으면 그 칸이, 아니면 지금 보던 첫 칸이 새 레이아웃에서도 보이게 한다.
    const base = pageBase.value
    const selectedVisible = selectedSlot.value >= base && selectedSlot.value < base + layout.value
    const anchor = selectedVisible ? selectedSlot.value : base

    maximizedSlot.value = -1
    layout.value = cells
    page.value = clamp(Math.floor(anchor / cells), 0, pageCount.value - 1)
  }

  // 카메라를 칸에 배정하고 그 칸 번호를 돌려준다. 빈 칸이 없으면 -1.
  function assignCamera(cameraId: string, slot = -1): number {
    const slotGiven = slot >= 0 && slot < pageCount.value * layout.value
    const existing = assignments.value.find((item) => item.cameraId === cameraId)

    if (existing) {
      if (slotGiven && existing.slot !== slot) {
        // 이미 배정된 카메라를 옮긴다. 그 칸에 다른 카메라가 있으면 자리를 맞바꾼다.
        const other = assignmentAt(slot)
        if (other) {
          other.slot = existing.slot
        }
        existing.slot = slot
      }
      return existing.slot
    }

    let target = slot
    if (slotGiven) {
      assignments.value = assignments.value.filter((item) => item.slot !== slot)
    } else {
      target = -1
      for (let i = 0; i < MAX_CHANNELS; ++i) {
        if (!assignmentAt(i)) {
          target = i
          break
        }
      }
      if (target < 0) {
        return -1
      }
    }
    assignments.value.push({ cameraId, slot: target, paused: false })
    return target
  }

  function removeCamera(cameraId: string) {
    assignments.value = assignments.value.filter((item) => item.cameraId !== cameraId)
  }

  // 엔진 목록에 없는 카메라의 배정을 지운다.
  function keepOnly(cameraIds: Set<string>) {
    assignments.value = assignments.value.filter((item) => cameraIds.has(item.cameraId))
  }

  function setPaused(cameraId: string, paused: boolean) {
    const item = assignments.value.find((entry) => entry.cameraId === cameraId)
    if (item) {
      item.paused = paused
    }
  }

  function toggleMaximize(slot: number) {
    maximizedSlot.value = isMaximized.value ? -1 : slot
  }

  return {
    selectedCameraId,
    layout,
    page,
    selectedSlot,
    maximizedSlot,
    assignments,
    pageBase,
    pageCount,
    isMaximized,
    cameraName,
    assignmentAt,
    setPage,
    showSlot,
    setLayout,
    assignCamera,
    removeCamera,
    keepOnly,
    setPaused,
    toggleMaximize,
  }
})
