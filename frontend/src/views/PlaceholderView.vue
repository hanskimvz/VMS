<script setup lang="ts">
// 아직 만들지 않은 탭의 자리.
defineProps<{ title: string }>()
</script>

<template>
  <div class="placeholder">{{ title }}</div>
</template>

<style scoped>
.placeholder {
  flex: 1;
  display: flex;
  align-items: center;
  justify-content: center;
  color: var(--text-muted);
  font-size: 16px;
}
</style>
