import { ref } from 'vue'
import { defineStore } from 'pinia'

// 화면 아래 상태 표시줄의 메시지 (QStatusBar::showMessage 와 같은 동작).
export const useStatusStore = defineStore('status', () => {
  const message = ref('')
  let timer: number | undefined

  // timeoutMs 가 0 이면 다음 메시지가 올 때까지 남는다.
  function showMessage(text: string, timeoutMs = 0) {
    window.clearTimeout(timer)
    message.value = text
    if (timeoutMs > 0) {
      timer = window.setTimeout(() => {
        message.value = ''
      }, timeoutMs)
    }
  }

  return { message, showMessage }
})
