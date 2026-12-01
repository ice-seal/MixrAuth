<script setup lang="ts">
import { useAuthStore } from '@/store'
import AdminDashboard from './components/AdminDashboard.vue'
import AgentDashboard from './components/AgentDashboard.vue'

const authStore = useAuthStore()
</script>

<template>
  <AdminDashboard v-if="authStore.isAdmin" />
  <AgentDashboard v-else />
</template>
