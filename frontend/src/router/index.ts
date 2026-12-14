import { createRouter, createWebHistory } from 'vue-router'
import LiveView from '../views/LiveView.vue'
import PlaceholderView from '../views/PlaceholderView.vue'

// 위쪽 탭 하나가 경로 하나다. 순서와 이름은 VMS.exe 의 탭과 같다.
const router = createRouter({
  history: createWebHistory(import.meta.env.BASE_URL),
  routes: [
    { path: '/', name: 'live', component: LiveView, meta: { tab: 'Main View' } },
    {
      path: '/devices',
      name: 'devices',
      component: PlaceholderView,
      props: { title: 'Device Manage' },
      meta: { tab: 'Device Manage' },
    },
    {
      path: '/playback',
      name: 'playback',
      component: PlaceholderView,
      props: { title: 'Playback' },
      meta: { tab: 'Playback' },
    },
    {
      path: '/schedule',
      name: 'schedule',
      component: PlaceholderView,
      props: { title: 'Record Schedule' },
      meta: { tab: 'Record Schedule' },
    },
    {
      path: '/settings',
      name: 'settings',
      component: PlaceholderView,
      props: { title: 'Sys. Settings' },
      meta: { tab: 'Sys. Settings' },
    },
  ],
})

export default router
