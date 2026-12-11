#pragma once

// Calls the Proxmox REST API. kind: "qemu" (VM) or "lxc" (container).
// action: "start" | "shutdown". Returns HTTP code (0 = connection failure).
int proxmoxAction(int id, const char* kind, const char* action);
