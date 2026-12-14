<script setup lang="ts">
import { ref } from 'vue'
import { CAMERA_MIME } from '@/dragdrop'
import type { Camera } from '@/api/types'
import { useEngineStore } from '@/stores/engine'
import { useLiveStore } from '@/stores/live'
import { useStatusStore } from '@/stores/status'

// 왼쪽 카메라 트리 (apps/vms/camera_tree.cpp). 그룹은 아직 "Default" 하나뿐이다.
const engine = useEngineStore()
const live = useLiveStore()
const status = useStatusStore()
const expanded = ref(true)

// 상태 점은 엔진이 스트림 상태에서 계산한 status 를 따른다 (online 이면 초록, 그 밖은 빨강).
function isOnline(camera: Camera): boolean {
  return camera.status === 'online'
}

function tooltip(camera: Camera): string {
  const lines = [camera.name]
  if (camera.ip) {
    lines.push(`IP: ${camera.ip}`) // 접속 정보는 관리자에게만 온다
  }
  lines.push(`Status: ${isOnline(camera) ? 'Online' : 'Offline'}`)
  return lines.join('\n')
}

function onSelect(camera: Camera) {
  live.selectedCameraId = camera.id
  status.showMessage(`Selected: ${camera.name}`, 2000)
}

// 두 번 누르면 비어 있는 첫 칸에 배정하고 그 칸이 있는 페이지를 보여 준다.
function onDoubleClick(camera: Camera) {
  const slot = live.assignCamera(camera.id)
  if (slot < 0) {
    status.showMessage('No free channel. Remove a camera from the live view first.', 4000)
    return
  }
  live.showSlot(slot)
  live.selectedSlot = slot
}

function onDragStart(event: DragEvent, camera: Camera) {
  event.dataTransfer?.setData(CAMERA_MIME, camera.id)
  if (event.dataTransfer) {
    event.dataTransfer.effectAllowed = 'move'
  }
}
</script>

<template>
  <div class="camera-tree">
    <div class="group" @dblclick="expanded = !expanded">
      <span class="arrow" @click="expanded = !expanded">{{ expanded ? '▾' : '▸' }}</span>
      Default ({{ engine.cameras.length }})
    </div>
    <ul v-show="expanded">
      <li
        v-for="camera in engine.cameras"
        :key="camera.id"
        :class="{ selected: camera.id === live.selectedCameraId }"
        :title="tooltip(camera)"
        draggable="true"
        @click="onSelect(camera)"
        @dblclick="onDoubleClick(camera)"
        @dragstart="onDragStart($event, camera)"
      >
        <span class="dot" :class="isOnline(camera) ? 'online' : 'offline'"></span>
        {{ camera.name }}
      </li>
    </ul>
  </div>
</template>

<style scoped>
.camera-tree {
  flex: 1;
  min-height: 0;
  overflow-y: auto;
  background: var(--panel);
  color: var(--text-dim);
}

.group {
  padding: 4px 2px;
  color: #e0e0e0;
  font-weight: bold;
}

.arrow {
  display: inline-block;
  width: 16px;
  text-align: center;
  cursor: pointer;
}

ul {
  margin: 0;
  padding: 0;
  list-style: none;
}

li {
  display: flex;
  align-items: center;
  gap: 6px;
  padding: 4px 2px 4px 22px;
  white-space: nowrap;
  overflow: hidden;
  text-overflow: ellipsis;
}

li:hover {
  background: #2a2d2e;
}

li.selected {
  background: var(--selection);
  color: white;
}

.dot {
  flex: none;
  width: 10px;
  height: 10px;
  border-radius: 50%;
}

.dot.online {
  background: radial-gradient(circle at 40% 30%, #96ffb4 0, var(--online) 45%);
}

.dot.offline {
  background: var(--offline);
}
</style>
