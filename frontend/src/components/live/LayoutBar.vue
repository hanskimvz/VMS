<script setup lang="ts">
import { LAYOUTS, useLiveStore, type LayoutCells } from '@/stores/live'
import { useStatusStore } from '@/stores/status'

// 아래쪽 레이아웃 선택 줄 (MainWindow::setupLayoutButtons). 아이콘은 24x24 안에 회색 칸을 그린다.
const live = useLiveStore()
const status = useStatusStore()

interface IconRect {
  x: number
  y: number
  width: number
  height: number
}

const PADDING = 3
const SPACING = 1
const AVAILABLE = 24 - 2 * PADDING

function iconRects(cells: LayoutCells): IconRect[] {
  if (cells === 8) {
    // 1+7: 왼쪽 큰 화면 + 오른쪽 작은 화면 4개
    const mainWidth = Math.floor((AVAILABLE * 3) / 4) - SPACING
    const smallHeight = Math.floor((AVAILABLE - 3 * SPACING) / 4)
    const rects: IconRect[] = [{ x: PADDING, y: PADDING, width: mainWidth, height: AVAILABLE }]
    for (let i = 0; i < 4; ++i) {
      rects.push({
        x: PADDING + mainWidth + SPACING,
        y: PADDING + i * (smallHeight + SPACING),
        width: Math.floor(AVAILABLE / 4),
        height: smallHeight,
      })
    }
    return rects
  }

  const side = Math.sqrt(cells)
  const size = Math.floor((AVAILABLE - (side - 1) * SPACING) / side)
  const rects: IconRect[] = []
  for (let row = 0; row < side; ++row) {
    for (let column = 0; column < side; ++column) {
      rects.push({
        x: PADDING + column * (size + SPACING),
        y: PADDING + row * (size + SPACING),
        width: size,
        height: size,
      })
    }
  }
  return rects
}

function onClick(cells: LayoutCells) {
  live.setLayout(cells)
  status.showMessage(`Layout: ${cells} cells`, 2000)
}
</script>

<template>
  <div class="layout-bar">
    <button v-for="cells in LAYOUTS" :key="cells" @click="onClick(cells)">
      <svg width="24" height="24" viewBox="0 0 24 24">
        <rect
          v-for="(rect, index) in iconRects(cells)"
          :key="index"
          v-bind="rect"
          fill="#969696"
        />
      </svg>
    </button>
  </div>
</template>

<style scoped>
.layout-bar {
  flex: none;
  display: flex;
  justify-content: flex-end;
  align-items: center;
  gap: 3px;
  height: 40px;
  padding: 5px 10px;
  background: var(--window);
}

button {
  display: flex;
  align-items: center;
  justify-content: center;
  width: 32px;
  height: 32px;
  padding: 0;
  border: 1px solid var(--border);
  border-radius: 3px;
  background: var(--input);
  cursor: pointer;
}

button:hover {
  border-color: #7a7a7a;
  background: #4a4a4a;
}

button:active {
  background: var(--select-frame);
}
</style>
