<script setup lang="ts">
import { computed, ref } from 'vue'
import { RouterLink, RouterView, useRouter } from 'vue-router'
import logoUrl from '@/assets/logo.png'
import CameraTree from '@/components/live/CameraTree.vue'
import LayoutBar from '@/components/live/LayoutBar.vue'
import { useEngineStore } from '@/stores/engine'
import { useStatusStore } from '@/stores/status'

// 전체 틀 (MainWindow::setupUi): 위 헤더, 왼쪽 카메라 패널, 오른쪽 탭 내용 + 레이아웃 줄, 아래 상태 표시줄.
const router = useRouter()
const status = useStatusStore()
const tabs = router.getRoutes().map((route) => ({ path: route.path, label: String(route.meta.tab) }))

// 왼쪽 패널 폭: 처음 200px, 180~300px 사이에서 끌어 조절한다.
const sideWidth = ref(200)

function onSplitterDown(event: PointerEvent) {
  const handle = event.currentTarget as HTMLElement
  handle.setPointerCapture(event.pointerId)
  const move = (moveEvent: PointerEvent) => {
    sideWidth.value = Math.min(300, Math.max(180, moveEvent.clientX))
  }
  const up = () => {
    handle.removeEventListener('pointermove', move)
    handle.removeEventListener('pointerup', up)
  }
  handle.addEventListener('pointermove', move)
  handle.addEventListener('pointerup', up)
}

const aboutDialog = ref<HTMLDialogElement>()

// 엔진 접속은 앱이 뜰 때 한 번 시작하고, 끊기면 알아서 다시 붙는다.
const engine = useEngineStore()
engine.start()

// 브라우저는 이 페이지를 내려준 주소로 엔진에 붙는다 (개발 서버에서는 프록시가 엔진으로 넘긴다).
const engineStatus = computed(() => {
  const address = location.host
  switch (engine.state) {
    case 'connected':
      return `Engine: connected (${address})`
    case 'connecting':
      return `Engine: connecting to ${address}…`
    default:
      return `Engine: not connected (${address})`
  }
})
</script>

<template>
  <header class="header-bar">
    <img class="logo" :src="logoUrl" alt="VMS" />
    <nav>
      <RouterLink v-for="tab in tabs" :key="tab.path" :to="tab.path" class="tab">
        {{ tab.label }}
      </RouterLink>
    </nav>
    <button class="info" title="About VMS" @click="aboutDialog?.showModal()">ℹ</button>
  </header>

  <main class="body">
    <aside class="side-panel" :style="{ width: `${sideWidth}px` }">
      <input class="search" type="text" placeholder="Search..." />
      <CameraTree />
    </aside>
    <div class="splitter" @pointerdown.prevent="onSplitterDown"></div>
    <section class="right-area">
      <RouterView />
      <LayoutBar />
    </section>
  </main>

  <footer class="status-bar">
    <span class="message">{{ status.message }}</span>
    <span class="engine" :class="engine.state">{{ engineStatus }}</span>
  </footer>

  <dialog ref="aboutDialog" class="about">
    <h3>VMS - Video Management System</h3>
    <p>Version 1.0.0</p>
    <p>Web client of the VMS engine.</p>
    <form method="dialog"><button>OK</button></form>
  </dialog>
</template>

<style scoped>
.header-bar {
  flex: none;
  display: flex;
  align-items: center;
  gap: 10px;
  height: 70px;
  padding: 5px 15px;
  background: linear-gradient(to right, #1a1a2e, #16213e);
}

.logo {
  max-width: 120px;
  max-height: 50px;
  margin-right: 30px;
}

nav {
  display: flex;
  gap: 10px;
  flex: 1;
}

.tab {
  display: flex;
  align-items: center;
  justify-content: center;
  width: 90px;
  height: 60px;
  padding: 5px 0;
  border-bottom: 3px solid transparent;
  white-space: nowrap;
  color: #aaaaaa;
  font-size: 11px;
  text-decoration: none;
}

.tab:hover {
  background: rgba(255, 255, 255, 0.1);
  color: white;
}

.tab.router-link-exact-active {
  border-bottom-color: var(--accent);
  color: var(--accent);
}

.info {
  width: 30px;
  height: 30px;
  padding: 0;
  border: 1px solid var(--border);
  border-radius: 15px;
  background: transparent;
  color: #aaa;
  font-size: 16px;
  cursor: pointer;
}

.info:hover {
  background: rgba(255, 255, 255, 0.1);
}

.body {
  flex: 1;
  min-height: 0;
  display: flex;
}

.side-panel {
  flex: none;
  display: flex;
  flex-direction: column;
  gap: 5px;
  padding: 5px;
  background: var(--panel);
}

.search {
  flex: none;
  padding: 5px;
  border: 1px solid var(--border);
  border-radius: 3px;
  background: var(--input);
  color: white;
  outline: none;
  user-select: text;
}

/* 보이는 선은 1px 이지만 잡기 쉽게 양옆으로 3px 씩 더 받는다. */
.splitter {
  position: relative;
  flex: none;
  width: 1px;
  background: #3c3c3c;
  cursor: col-resize;
}

.splitter::after {
  content: '';
  position: absolute;
  inset: 0 -3px;
  z-index: 1;
}

.right-area {
  flex: 1;
  min-width: 0;
  display: flex;
  flex-direction: column;
}

.status-bar {
  flex: none;
  display: flex;
  align-items: center;
  justify-content: space-between;
  height: 22px;
  padding: 0 6px;
  background: var(--window);
  color: var(--text-muted);
}

.status-bar .engine {
  padding: 0 8px;
  color: var(--offline);
}

.status-bar .engine.connected {
  color: var(--online);
}

.status-bar .engine.connecting {
  color: var(--warning);
}

.about {
  min-width: 320px;
  padding: 16px 20px;
  border: 1px solid var(--menu-border);
  background: var(--menu);
  color: var(--text);
}

.about::backdrop {
  background: rgba(0, 0, 0, 0.4);
}

.about h3 {
  margin: 0 0 8px;
}

.about form {
  margin-top: 16px;
  text-align: right;
}

.about button {
  min-width: 75px;
  padding: 4px 12px;
  border: 1px solid var(--border);
  border-radius: 3px;
  background: var(--input);
  cursor: pointer;
}
</style>
