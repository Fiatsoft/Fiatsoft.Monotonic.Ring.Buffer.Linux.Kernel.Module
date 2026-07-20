# ABI Surface

Ringbuf exposes three primary user-visible interfaces:

* character-device operations under `/dev/ringbuf_*`
* sysfs management and provisioning
* debugfs observational projections

The ABI is intentionally small and explicit.

---

# Device Interface

Devices are exposed as character devices:

```text
/dev/ringbuf_<name>
```

Supported operations include:

* `open()`
* `close()`
* `read()`
* `write()`
* `writev()`
* `poll()`
* `mmap()`
* `ioctl()`

The module is designed around mmap-assisted shared-memory access with standard file-descriptor semantics.

---

# Reader Ownership Model

Each device permits one exclusive claimed reader.

A reader initially obtains an ordinary read file descriptor with:

```c
open(path, O_RDONLY)
```

The reader then acquires exclusive ownership with:

```c
ioctl(fd, RBUF_IOC_CLAIM)
```

The claimed reader owns:

* reader progression
* tail advancement
* flush operations
* device spin-policy mutation
* device spin-budget mutation

Claim ownership is automatically released when the owning file descriptor is closed or the process exits.

A second reader may open the device for observational access, but operations requiring reader ownership are rejected unless the file descriptor is the current claimed reader.

---

# Writer Ownership Model

Each device permits one exclusive active writer.

The active writer is acquired implicitly on:

```c
open(path, O_WRONLY)
```

and released on close or process exit.

Additional write opens fail with:

```text
-EBUSY
```

The write path assumes a single owner; concurrent writer correctness is not supported in this release.

---

# Shared-Memory Interface

The ring buffer may be mapped with `mmap()`.

The shared-memory header contains monotonically increasing logical byte positions:

```c
struct rbuf_shm {
    uint64_t head;
    uint64_t tail;
    uint8_t  data[];
};
```

The logical occupancy is:

```text
head - tail
```

The physical data index is derived from the logical position and the ring mask.

The implementation relies on the invariant:

```text
0 <= (head - tail) <= capacity
```

The monotonic-position design avoids the ambiguity associated with ordinary wrapping head/tail indices.

The shared-memory layout is part of the ABI and is described by the offsets exported in the shared ABI header.

---

# IOCTL Interface

The ioctl ABI is intentionally narrow.

The current ioctl operations are:

| ioctl                  | Direction | Argument               | Purpose                            |
| ---------------------- | --------- | ---------------------- | ---------------------------------- |
| `RBUF_IOC_CLAIM`       | —         | —                      | Acquire exclusive reader ownership |
| `RBUF_IOC_ADVANCE`     | write     | `uint32_t`             | Advance reader progression         |
| `RBUF_IOC_INFO`        | read      | `struct rbuf_info`     | Query runtime state                |
| `RBUF_IOC_RELEASE`     | —         | —                      | Release reader ownership           |
| `RBUF_IOC_QUERY_STATE` | read      | `struct ringbuf_state` | Query ownership/state metadata     |
| `RBUF_IOC_SPIN_POLICY` | write     | `int`                  | Change per-device spin policy      |
| `RBUF_IOC_FLUSH`       | write     | `int`                  | Discard unread device contents     |
| `RBUF_IOC_SPIN_BUDGET` | write     | `uint32_t`             | Change per-device spin budget      |

The ioctl command numbers are defined in:

```text
ringbuf_abi.h
```

The command namespace is:

```c
#define RBUF_IOC_MAGIC 'r'
```

The command numbers are part of the userspace ABI and must not be renumbered after publication.

New commands should use previously unused command numbers.

---

# Reader-Owned Operations

The following operations require the caller to be the current claimed reader:

```text
RBUF_IOC_ADVANCE
RBUF_IOC_FLUSH
RBUF_IOC_SPIN_POLICY
RBUF_IOC_SPIN_BUDGET
```

An unauthorized caller receives:

```text
-EPERM
```

The ownership check is based on the specific claimed reader context rather than merely on the existence of a read file descriptor.

---

# Spin Policy

The device spin policy controls the behavior of writers when the ring is full.

The supported policies are defined by the shared ABI:

```text
busy
sleep
adaptive
```

The policy is a per-device runtime setting.

`RBUF_IOC_SPIN_POLICY` changes the policy of the device.

Policy mutation is restricted to the claimed reader and, in the current implementation, may be subject to the device-idle requirement associated with policy changes.

The exact policy values and their numeric ABI values are defined by:

```c
RBUF_MASTER_LIST
```

in the shared ABI header.

---

# Spin Budget

The spin budget controls the bounded spin threshold used by the adaptive spin policy.

The budget is a per-device runtime setting.

It may be changed with:

```c
uint32_t budget;

ioctl(fd, RBUF_IOC_SPIN_BUDGET, &budget);
```

The operation:

* requires the caller to be the claimed reader
* validates the supplied value
* updates the per-device budget on success
* leaves the previous value unchanged on validation failure

The budget is also visible through:

```c
RBUF_IOC_INFO
```

as:

```c
struct rbuf_info {
    ...
    uint32_t spin_budget;
    ...
};
```

The valid range is defined by the kernel's spin-budget validation policy.

The budget is intended to be mutable while writer activity is in progress. This allows an operator or control process to adjust adaptive spinning without stopping or recreating the device.

---

# Flush

`RBUF_IOC_FLUSH` discards the unread logical contents of the device.

The operation advances the logical tail to the current head.

For a claimed reader, the reader's progression state is also synchronized with the new position.

The operation updates flush statistics and wakes relevant waiters.

The operation requires reader ownership.

---

# Runtime Information

`RBUF_IOC_INFO` returns:

```c
struct rbuf_info {
    uint32_t abi_version;

    uint64_t size;
    uint64_t cap;

    uint64_t head;
    uint64_t tail;

    uint32_t writer_policy;
    uint32_t reader_policy;
    uint32_t spin_policy;
    uint32_t spin_budget;

    uint32_t numa_node;
    uint32_t flags;

    uint32_t reserved[8];
};
```

The `abi_version` field identifies the ABI layout version.

The `reserved` fields are retained for future extension and should be initialized to zero by the kernel and ignored by userspace.

The structure's layout and size are part of the ABI.

---

# Sysfs Interface

Sysfs is used for:

* module-level configuration
* runtime device creation and removal
* default policy management
* per-device runtime configuration

The class-level interface is exposed under:

```text
/sys/class/ringbuf/
```

Representative entries include:

| Entry           | Purpose                                              |
| --------------- | ---------------------------------------------------- |
| `add_device`    | Create a device dynamically                          |
| `remove_device` | Remove a device gracefully                           |
| `spin_budget`   | Default spin budget for subsequently created devices |

Each device also exposes its own configuration attributes, including:

```text
/sys/class/ringbuf/<device>/spin_budget
```

The class-level `spin_budget` acts as a creation-time default.

Changing the class-level default does not retroactively modify the spin budget of existing devices.

The per-device `spin_budget` attribute modifies the budget of that device.

Device provisioning occurs either:

* at module insertion time through module parameters
* dynamically through sysfs

---

# DebugFS Interface

DebugFS projections are observational only.

Representative entries include:

```text
/sys/kernel/debug/ringbuf/ringbuf_<name>/
```

| Projection | Semantics                       |
| ---------- | ------------------------------- |
| `tap`      | Snapshot of unread visible data |
| `dump`     | Snapshot of backing memory      |
| `info`     | Runtime device metadata         |
| `stats`    | Counters and diagnostic state   |

These projections are intended for:

* diagnostics
* validation
* testing
* observability

They are not synchronization primitives.

`dump` is not guaranteed to preserve logical ordering after wrap.

---

# ABI Stability Notes

The following are ABI-sensitive:

* ioctl command numbers
* ioctl argument sizes and types
* shared-memory structure layout
* `struct rbuf_info` layout
* enum values exposed through the shared ABI
* the meaning of existing ioctl operations

The ioctl command numbers are append-only. Existing command numbers must not be renumbered or reused for a different operation.

The `struct rbuf_info` structure contains reserved space for future extension.

The ABI version field is available for future incompatible layout changes.

Behavioral extensions should preserve existing ownership and synchronization guarantees wherever possible.

Future revisions may extend:

* observability tooling
* benchmark interfaces
* additional policy controls
* optional queue semantics

without changing the core ownership model.
