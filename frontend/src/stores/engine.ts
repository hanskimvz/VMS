import { ref } from 'vue'
import { defineStore } from 'pinia'
import { apiGet, startEngine, type EngineState } from '@/api/engine'
import type { Camera, CameraStatusUpdate, EngineEvent, ListBody } from '@/api/types'
import { useLiveStore } from './live'

// 엔진 접속 상태와 엔진의 카메라 목록 (libs/engine_client/remote_device_registry.cpp 에 해당).
// 목록은 (다시) 붙을 때마다 통째로 읽고, 그 사이의 변화는 camera.* 이벤트로 따라간다.
export const useEngineStore = defineStore('engine', () => {
  const state = ref<EngineState>('connecting')
  const cameras = ref<Camera[]>([])

  function cameraById(id: string): Camera | undefined {
    return cameras.value.find((camera) => camera.id === id)
  }

  async function loadCameras() {
    try {
      const body = await apiGet<ListBody<Camera>>('/cameras')
      cameras.value = body.items
      // 끊겨 있던 동안 지워진 카메라는 라이브 화면에서도 뺀다.
      useLiveStore().keepOnly(new Set(body.items.map((camera) => camera.id)))
    } catch (error) {
      // 접속이 다시 끊긴 경우다. 다음에 붙을 때 다시 읽는다.
      console.warn('camera list:', error)
    }
  }

  function upsert(camera: Camera) {
    const index = cameras.value.findIndex((item) => item.id === camera.id)
    if (index >= 0) {
      cameras.value[index] = camera
    } else {
      cameras.value.push(camera)
    }
  }

  function onEvent(event: EngineEvent) {
    switch (event.type) {
      case 'camera.added':
      case 'camera.updated':
        upsert(event.data as Camera)
        break
      case 'camera.removed': {
        const { id } = event.data as { id: string }
        cameras.value = cameras.value.filter((camera) => camera.id !== id)
        useLiveStore().removeCamera(id)
        break
      }
      case 'camera.status': {
        const update = event.data as CameraStatusUpdate
        const camera = cameraById(update.id)
        if (camera) {
          Object.assign(camera, update)
        }
        break
      }
    }
  }

  function start() {
    startEngine({
      onState: (next) => {
        state.value = next
      },
      onConnected: loadCameras,
      onEvent,
    })
  }

  return { state, cameras, cameraById, start }
})
