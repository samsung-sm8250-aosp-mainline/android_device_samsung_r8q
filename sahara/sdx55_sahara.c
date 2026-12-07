// SPDX-License-Identifier: Apache-2.0

#define LOG_TAG "sdx55_sahara"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/inotify.h>
#include <sys/stat.h>
#include <unistd.h>

#ifdef __ANDROID__
#include <log/log.h>
#else
#define ALOGI(...) do { printf("I " LOG_TAG ": " __VA_ARGS__); putchar('\n'); } while (0)
#define ALOGW(...) do { printf("W " LOG_TAG ": " __VA_ARGS__); putchar('\n'); } while (0)
#define ALOGE(...) do { fprintf(stderr, "E " LOG_TAG ": " __VA_ARGS__); putc('\n', stderr); } while (0)
#endif

#define SAHARA_HELLO_CMD		0x01U
#define SAHARA_HELLO_RESP_CMD		0x02U
#define SAHARA_READ_DATA_CMD		0x03U
#define SAHARA_END_OF_IMAGE_CMD		0x04U
#define SAHARA_DONE_CMD			0x05U
#define SAHARA_DONE_RESP_CMD		0x06U
#define SAHARA_RESET_CMD		0x07U
#define SAHARA_RESET_RESP_CMD		0x08U
#define SAHARA_MEM_DEBUG_CMD		0x09U
#define SAHARA_MEM_READ_CMD		0x0aU
#define SAHARA_CMD_READY_CMD		0x0bU
#define SAHARA_SWITCH_MODE_CMD		0x0cU
#define SAHARA_MEM_DEBUG64_CMD		0x10U
#define SAHARA_MEM_READ64_CMD		0x11U
#define SAHARA_READ_DATA64_CMD		0x12U

#define SAHARA_MODE_IMAGE_TX_PENDING	0x0U
#define SAHARA_MODE_IMAGE_TX_COMPLETE	0x1U
#define SAHARA_MODE_MEMORY_DEBUG	0x2U
#define SAHARA_MODE_COMMAND		0x3U

#define SAHARA_STATUS_SUCCESS		0x0U
#define SAHARA_VERSION			0x2U
#define SAHARA_VERSION_COMPAT		0x1U

#define SAHARA_MAX_PKT_SIZE		4096U
#define SAHARA_TX_CHUNK_SIZE		32768U
#define SAHARA_TABLE_STR_LEN		20U
#define SAHARA_MAX_WORKERS		16U

struct sahara_hdr {
	uint32_t cmd;
	uint32_t length;
} __attribute__((packed));

struct sahara_hello_pkt {
	struct sahara_hdr hdr;
	uint32_t version;
	uint32_t version_compat;
	uint32_t max_length;
	uint32_t mode;
	uint32_t reserved[6];
} __attribute__((packed));

struct sahara_hello_resp_pkt {
	struct sahara_hdr hdr;
	uint32_t version;
	uint32_t version_compat;
	uint32_t status;
	uint32_t mode;
	uint32_t reserved[6];
} __attribute__((packed));

struct sahara_read_data_pkt {
	struct sahara_hdr hdr;
	uint32_t image_id;
	uint32_t offset;
	uint32_t length;
} __attribute__((packed));

struct sahara_read_data64_pkt {
	struct sahara_hdr hdr;
	uint64_t image_id;
	uint64_t offset;
	uint64_t length;
} __attribute__((packed));

struct sahara_end_of_image_pkt {
	struct sahara_hdr hdr;
	uint32_t image_id;
	uint32_t status;
} __attribute__((packed));

struct sahara_done_resp_pkt {
	struct sahara_hdr hdr;
	uint32_t image_tx_status;
} __attribute__((packed));

struct sahara_switch_mode_pkt {
	struct sahara_hdr hdr;
	uint32_t mode;
} __attribute__((packed));

struct sahara_mem_debug_pkt {
	struct sahara_hdr hdr;
	uint32_t table_addr;
	uint32_t table_len;
} __attribute__((packed));

struct sahara_mem_debug64_pkt {
	struct sahara_hdr hdr;
	uint64_t table_addr;
	uint64_t table_len;
} __attribute__((packed));

struct sahara_mem_read_pkt {
	struct sahara_hdr hdr;
	uint32_t addr;
	uint32_t len;
} __attribute__((packed));

struct sahara_mem_read64_pkt {
	struct sahara_hdr hdr;
	uint64_t addr;
	uint64_t len;
} __attribute__((packed));

struct sahara_debug_entry32 {
	uint32_t type;
	uint32_t addr;
	uint32_t len;
	char desc[SAHARA_TABLE_STR_LEN];
	char filename[SAHARA_TABLE_STR_LEN];
} __attribute__((packed));

struct sahara_debug_entry64 {
	uint64_t type;
	uint64_t addr;
	uint64_t len;
	char desc[SAHARA_TABLE_STR_LEN];
	char filename[SAHARA_TABLE_STR_LEN];
} __attribute__((packed));

struct image_map_entry {
	uint32_t id;
	const char *primary;
	const char *fallback;
};

static const struct image_map_entry sdx55m_image_map[] = {
	{ 6,  "/vendor/firmware-modem/image/sdx55m/apps.mbn",            NULL },
	{ 8,  "/vendor/firmware-modem/image/sdx55m/qdsp6sw.mbn",         NULL },
	{ 16, "/dev/block/by-name/mdm1m9kefs1",
	      "/vendor/firmware-modem/image/sdx55m/efs1.bin" },
	{ 17, "/dev/block/by-name/mdm1m9kefs2",
	      "/vendor/firmware-modem/image/sdx55m/efs2.bin" },
	{ 20, "/dev/block/by-name/mdm1m9kefs3",
	      "/vendor/firmware-modem/image/sdx55m/efs3.bin" },
	{ 21, "/vendor/firmware-modem/image/sdx55m/sbl1.mbn",            NULL },
	{ 23, "/vendor/firmware-modem/image/sdx55m/aop.mbn",             NULL },
	{ 25, "/vendor/firmware-modem/image/sdx55m/tz.mbn",              NULL },
	{ 29, "/vendor/firmware-modem/image/sdx55m/acdb.mbn",            NULL },
	{ 33, "/vendor/firmware-modem/image/sdx55m/hyp.mbn",             NULL },
	{ 34, "/vendor/firmware-modem/image/sdx55m/mdmddr.mbn",
	      "/dev/block/by-name/mdmddr" },
	{ 36, "/vendor/firmware-modem/image/sdx55m/multi_image_qti.mbn", NULL },
	{ 37, "/vendor/firmware-modem/image/sdx55m/multi_image.mbn",     NULL },
	{ 38, "/vendor/firmware-modem/image/sdx55m/xbl_cfg.elf",
	      "/vendor/firmware-modem/image/sdx55m/xbl_config.elf" },
	{ 40, "/vendor/firmware-modem/image/sdx55m/apdp.mbn",            NULL },
	{ 41, "/vendor/firmware-modem/image/sdx55m/devcfg.mbn",          NULL },
	{ 42, "/vendor/firmware-modem/image/sdx55m/sec.elf",             NULL },
};

struct worker_slot {
	bool active;
	bool is_efs;
	char path[272];
};

static pthread_mutex_t workers_lock = PTHREAD_MUTEX_INITIALIZER;
static struct worker_slot worker_slots[SAHARA_MAX_WORKERS];

static int read_exact(int fd, void *buf, size_t len)
{
	uint8_t *p = buf;
	size_t total = 0;

	while (total < len) {
		ssize_t n = read(fd, p + total, len - total);

		if (n < 0) {
			if (errno == EINTR)
				continue;
			return -1;
		}
		if (n == 0)
			return 0;
		total += (size_t)n;
	}

	return 1;
}

static int write_exact(int fd, const void *buf, size_t len)
{
	const uint8_t *p = buf;
	size_t total = 0;

	while (total < len) {
		size_t chunk = len - total;

		if (chunk > SAHARA_TX_CHUNK_SIZE)
			chunk = SAHARA_TX_CHUNK_SIZE;

		ssize_t n = write(fd, p + total, chunk);

		if (n < 0) {
			if (errno == EINTR)
				continue;
			return -1;
		}
		if (n == 0) {
			errno = EIO;
			return -1;
		}
		total += (size_t)n;
	}

	return 0;
}

static int send_simple_cmd(int fd, uint32_t cmd)
{
	struct sahara_hdr hdr = {
		.cmd = cmd,
		.length = sizeof(hdr),
	};

	return write_exact(fd, &hdr, sizeof(hdr));
}

static int open_mapped_image(uint32_t image_id, const char **chosen_path)
{
	size_t i;

	for (i = 0; i < sizeof(sdx55m_image_map) / sizeof(sdx55m_image_map[0]); i++) {
		const struct image_map_entry *ent = &sdx55m_image_map[i];
		int img_fd;

		if (ent->id != image_id)
			continue;

		img_fd = open(ent->primary, O_RDONLY | O_CLOEXEC);
		if (img_fd >= 0) {
			*chosen_path = ent->primary;
			return img_fd;
		}
		if (ent->fallback) {
			img_fd = open(ent->fallback, O_RDONLY | O_CLOEXEC);
			if (img_fd >= 0) {
				*chosen_path = ent->fallback;
				return img_fd;
			}
		}

		ALOGE("Cannot open image %u (%s): %s", image_id, ent->primary,
		      strerror(errno));
		return -1;
	}

	ALOGE("Unknown Sahara image id %u requested", image_id);
	return -1;
}

static int handle_read_data(int dev_fd, uint32_t image_id, uint64_t offset,
			    uint64_t length, uint32_t *active_id,
			    int *active_fd, uint8_t *xfer_buf)
{
	const char *path = NULL;
	uint64_t rem = length;
	uint64_t pos = offset;

	if (*active_fd >= 0 && *active_id != image_id) {
		close(*active_fd);
		*active_fd = -1;
	}

	if (*active_fd < 0) {
		*active_fd = open_mapped_image(image_id, &path);
		if (*active_fd < 0) {
			send_simple_cmd(dev_fd, SAHARA_RESET_CMD);
			return -1;
		}
		*active_id = image_id;
		ALOGI("Serving image %u from %s", image_id, path);
	}

	while (rem > 0) {
		size_t chunk = rem > SAHARA_TX_CHUNK_SIZE ?
			SAHARA_TX_CHUNK_SIZE : (size_t)rem;
		ssize_t n = pread(*active_fd, xfer_buf, chunk, (off_t)pos);

		if (n <= 0) {
			if (n < 0 && errno == EINTR)
				continue;
			ALOGE("Read failed for image %u at offset %llu: %s",
			      image_id, (unsigned long long)pos,
			      n == 0 ? "EOF" : strerror(errno));
			send_simple_cmd(dev_fd, SAHARA_RESET_CMD);
			return -1;
		}

		if (write_exact(dev_fd, xfer_buf, (size_t)n) < 0) {
			ALOGE("Write failed to %s: %s", "MHI", strerror(errno));
			return -1;
		}

		pos += (uint64_t)n;
		rem -= (uint64_t)n;
	}

	return 0;
}

static const char *map_efs_partition(const char *filename)
{
	if (strstr(filename, "fs1") || strstr(filename, "efs1"))
		return "/dev/block/by-name/mdm1m9kefs1";
	if (strstr(filename, "fs2") || strstr(filename, "efs2"))
		return "/dev/block/by-name/mdm1m9kefs2";
	if (strstr(filename, "fs3") || strstr(filename, "efs3"))
		return "/dev/block/by-name/mdm1m9kefs3";

	return NULL;
}

static int read_mem_region(int dev_fd, bool is_64bit, uint64_t addr,
			   uint64_t len, uint8_t *dst)
{
	if (is_64bit) {
		struct sahara_mem_read64_pkt req = {
			.hdr = { SAHARA_MEM_READ64_CMD, sizeof(req) },
			.addr = addr,
			.len = len,
		};

		if (write_exact(dev_fd, &req, sizeof(req)) < 0)
			return -1;
	} else {
		struct sahara_mem_read_pkt req = {
			.hdr = { SAHARA_MEM_READ_CMD, sizeof(req) },
			.addr = (uint32_t)addr,
			.len = (uint32_t)len,
		};

		if (write_exact(dev_fd, &req, sizeof(req)) < 0)
			return -1;
	}

	return read_exact(dev_fd, dst, (size_t)len) > 0 ? 0 : -1;
}

static int handle_efs_debug(int dev_fd, bool is_64bit, uint64_t table_addr,
			    uint64_t table_len, uint8_t *xfer_buf)
{
	uint8_t *table_buf;
	size_t entry_size = is_64bit ?
		sizeof(struct sahara_debug_entry64) :
		sizeof(struct sahara_debug_entry32);
	size_t count, i;

	if (!table_len || table_len > 65536U || (table_len % entry_size) != 0) {
		ALOGE("Invalid EFS debug table length %llu",
		      (unsigned long long)table_len);
		send_simple_cmd(dev_fd, SAHARA_RESET_CMD);
		return -1;
	}

	table_buf = malloc((size_t)table_len);
	if (!table_buf)
		return -1;

	if (read_mem_region(dev_fd, is_64bit, table_addr, table_len,
			    table_buf) < 0) {
		ALOGE("Failed to read EFS debug table");
		free(table_buf);
		send_simple_cmd(dev_fd, SAHARA_RESET_CMD);
		return -1;
	}

	count = (size_t)table_len / entry_size;
	for (i = 0; i < count; i++) {
		char fname[SAHARA_TABLE_STR_LEN + 1];
		uint64_t region_addr, region_len;
		const char *part_path;
		uint64_t off = 0;
		int out_fd;

		if (is_64bit) {
			const struct sahara_debug_entry64 *e =
				(const struct sahara_debug_entry64 *)table_buf + i;
			region_addr = e->addr;
			region_len = e->len;
			memcpy(fname, e->filename, SAHARA_TABLE_STR_LEN);
		} else {
			const struct sahara_debug_entry32 *e =
				(const struct sahara_debug_entry32 *)table_buf + i;
			region_addr = e->addr;
			region_len = e->len;
			memcpy(fname, e->filename, SAHARA_TABLE_STR_LEN);
		}
		fname[SAHARA_TABLE_STR_LEN] = '\0';

		part_path = map_efs_partition(fname);
		if (!part_path) {
			ALOGW("Skipping unknown EFS region '%s'", fname);
			continue;
		}

		out_fd = open(part_path, O_WRONLY | O_CLOEXEC);
		if (out_fd < 0) {
			ALOGE("Cannot open %s for EFS sync: %s", part_path,
			      strerror(errno));
			continue;
		}

		while (off < region_len) {
			uint64_t chunk = region_len - off;

			if (chunk > SAHARA_TX_CHUNK_SIZE)
				chunk = SAHARA_TX_CHUNK_SIZE;

			if (read_mem_region(dev_fd, is_64bit,
					    region_addr + off, chunk,
					    xfer_buf) < 0) {
				ALOGE("Failed reading EFS region '%s'", fname);
				break;
			}
			if (write_exact(out_fd, xfer_buf, (size_t)chunk) < 0) {
				ALOGE("Failed writing %s: %s", part_path,
				      strerror(errno));
				break;
			}
			off += chunk;
		}

		fsync(out_fd);
		close(out_fd);
		ALOGI("Synced EFS region '%s' (%llu bytes) -> %s", fname,
		      (unsigned long long)off, part_path);
	}

	free(table_buf);
	return send_simple_cmd(dev_fd, SAHARA_RESET_CMD);
}

static void sahara_serve(const char *dev_path, bool is_efs)
{
	uint8_t pkt_buf[SAHARA_MAX_PKT_SIZE];
	uint8_t *xfer_buf;
	uint32_t active_id = UINT32_MAX;
	int active_fd = -1;
	int dev_fd;

	dev_fd = open(dev_path, O_RDWR | O_CLOEXEC);
	if (dev_fd < 0) {
		ALOGE("Cannot open %s: %s", dev_path, strerror(errno));
		return;
	}

	xfer_buf = malloc(SAHARA_TX_CHUNK_SIZE);
	if (!xfer_buf) {
		close(dev_fd);
		return;
	}

	ALOGI("Attached to %s (%s)", dev_path, is_efs ? "EFS" : "SAHARA");

	for (;;) {
		struct sahara_hdr *hdr = (struct sahara_hdr *)pkt_buf;
		int rc = read_exact(dev_fd, hdr, sizeof(*hdr));

		if (rc <= 0) {
			ALOGI("%s disconnected (%s)", dev_path,
			      rc == 0 ? "EOF" : strerror(errno));
			break;
		}

		if (hdr->length < sizeof(*hdr) ||
		    hdr->length > SAHARA_MAX_PKT_SIZE) {
			ALOGE("Invalid packet length %u on %s", hdr->length,
			      dev_path);
			break;
		}

		if (hdr->length > sizeof(*hdr) &&
		    read_exact(dev_fd, pkt_buf + sizeof(*hdr),
			       hdr->length - sizeof(*hdr)) <= 0) {
			ALOGE("Truncated packet on %s", dev_path);
			break;
		}

		switch (hdr->cmd) {
		case SAHARA_HELLO_CMD: {
			const struct sahara_hello_pkt *in =
				(const struct sahara_hello_pkt *)pkt_buf;
			struct sahara_hello_resp_pkt resp;

			memset(&resp, 0, sizeof(resp));
			resp.hdr.cmd = SAHARA_HELLO_RESP_CMD;
			resp.hdr.length = sizeof(resp);
			resp.version = in->version ? in->version : SAHARA_VERSION;
			resp.version_compat = in->version_compat ?
				in->version_compat : SAHARA_VERSION_COMPAT;
			resp.status = SAHARA_STATUS_SUCCESS;
			resp.mode = in->mode;

			ALOGI("%s HELLO v%u mode=%u max_len=%u", dev_path,
			      in->version, in->mode, in->max_length);

			if (write_exact(dev_fd, &resp, sizeof(resp)) < 0) {
				ALOGE("Failed sending HELLO_RESP on %s: %s",
				      dev_path, strerror(errno));
				goto out;
			}
			break;
		}
		case SAHARA_READ_DATA_CMD: {
			const struct sahara_read_data_pkt *rd =
				(const struct sahara_read_data_pkt *)pkt_buf;

			if (handle_read_data(dev_fd, rd->image_id, rd->offset,
					     rd->length, &active_id,
					     &active_fd, xfer_buf) < 0)
				goto out_or_continue;
			break;
		}
		case SAHARA_READ_DATA64_CMD: {
			const struct sahara_read_data64_pkt *rd =
				(const struct sahara_read_data64_pkt *)pkt_buf;

			if (handle_read_data(dev_fd, (uint32_t)rd->image_id,
					     rd->offset, rd->length,
					     &active_id, &active_fd,
					     xfer_buf) < 0)
				goto out_or_continue;
			break;
		}
		case SAHARA_END_OF_IMAGE_CMD: {
			const struct sahara_end_of_image_pkt *eoi =
				(const struct sahara_end_of_image_pkt *)pkt_buf;

			if (active_fd >= 0) {
				close(active_fd);
				active_fd = -1;
			}
			active_id = UINT32_MAX;

			if (eoi->status != SAHARA_STATUS_SUCCESS) {
				ALOGE("%s END_OF_IMAGE id=%u failed status=%u",
				      dev_path, eoi->image_id, eoi->status);
				send_simple_cmd(dev_fd, SAHARA_RESET_CMD);
				break;
			}

			if (send_simple_cmd(dev_fd, SAHARA_DONE_CMD) < 0)
				goto out;
			break;
		}
		case SAHARA_DONE_RESP_CMD: {
			const struct sahara_done_resp_pkt *done =
				(const struct sahara_done_resp_pkt *)pkt_buf;

			ALOGI("%s DONE_RESP pending_status=%u", dev_path,
			      done->image_tx_status);
			break;
		}
		case SAHARA_CMD_READY_CMD: {
			struct sahara_switch_mode_pkt sw = {
				.hdr = { SAHARA_SWITCH_MODE_CMD, sizeof(sw) },
				.mode = SAHARA_MODE_IMAGE_TX_PENDING,
			};

			if (write_exact(dev_fd, &sw, sizeof(sw)) < 0)
				goto out;
			break;
		}
		case SAHARA_MEM_DEBUG_CMD: {
			const struct sahara_mem_debug_pkt *dbg =
				(const struct sahara_mem_debug_pkt *)pkt_buf;

			if (!is_efs) {
				ALOGW("%s crash memdump unexpected, resetting",
				      dev_path);
				send_simple_cmd(dev_fd, SAHARA_RESET_CMD);
				break;
			}
			if (handle_efs_debug(dev_fd, false, dbg->table_addr,
					     dbg->table_len, xfer_buf) < 0)
				goto out;
			break;
		}
		case SAHARA_MEM_DEBUG64_CMD: {
			const struct sahara_mem_debug64_pkt *dbg =
				(const struct sahara_mem_debug64_pkt *)pkt_buf;

			if (!is_efs) {
				ALOGW("%s crash memdump64 unexpected, resetting",
				      dev_path);
				send_simple_cmd(dev_fd, SAHARA_RESET_CMD);
				break;
			}
			if (handle_efs_debug(dev_fd, true, dbg->table_addr,
					     dbg->table_len, xfer_buf) < 0)
				goto out;
			break;
		}
		case SAHARA_RESET_RESP_CMD:
			ALOGI("%s RESET_RESP received", dev_path);
			break;
		default:
			ALOGW("%s unhandled Sahara cmd 0x%x (len=%u)", dev_path,
			      hdr->cmd, hdr->length);
			break;
		}
		continue;

out_or_continue:
		if (active_fd >= 0) {
			close(active_fd);
			active_fd = -1;
		}
		active_id = UINT32_MAX;
	}

out:
	if (active_fd >= 0)
		close(active_fd);
	free(xfer_buf);
	close(dev_fd);
}

static void *worker_main(void *arg)
{
	struct worker_slot *slot = arg;

	sahara_serve(slot->path, slot->is_efs);

	pthread_mutex_lock(&workers_lock);
	slot->active = false;
	slot->path[0] = '\0';
	pthread_mutex_unlock(&workers_lock);
	return NULL;
}

static bool has_suffix(const char *str, const char *suffix)
{
	size_t slen = strlen(str);
	size_t xlen = strlen(suffix);

	return slen >= xlen && strcmp(str + slen - xlen, suffix) == 0;
}

static void maybe_spawn_worker(const char *name)
{
	bool is_efs;
	char path[272];
	size_t i;

	if (strncmp(name, "mhi", 3) != 0)
		return;

	if (has_suffix(name, "_SAHARA"))
		is_efs = false;
	else if (has_suffix(name, "_EFS"))
		is_efs = true;
	else
		return;

	snprintf(path, sizeof(path), "/dev/%s", name);

	pthread_mutex_lock(&workers_lock);
	for (i = 0; i < SAHARA_MAX_WORKERS; i++) {
		if (worker_slots[i].active &&
		    strcmp(worker_slots[i].path, path) == 0) {
			pthread_mutex_unlock(&workers_lock);
			return;
		}
	}

	for (i = 0; i < SAHARA_MAX_WORKERS; i++) {
		if (!worker_slots[i].active) {
			pthread_t tid;
			pthread_attr_t attr;

			worker_slots[i].active = true;
			worker_slots[i].is_efs = is_efs;
			snprintf(worker_slots[i].path,
				 sizeof(worker_slots[i].path), "%s", path);

			pthread_attr_init(&attr);
			pthread_attr_setdetachstate(&attr,
						    PTHREAD_CREATE_DETACHED);
			if (pthread_create(&tid, &attr, worker_main,
					   &worker_slots[i]) != 0) {
				worker_slots[i].active = false;
				worker_slots[i].path[0] = '\0';
			}
			pthread_attr_destroy(&attr);
			break;
		}
	}
	pthread_mutex_unlock(&workers_lock);
}

static void scan_dev_dir(void)
{
	DIR *dir = opendir("/dev");
	struct dirent *de;

	if (!dir)
		return;

	while ((de = readdir(dir)) != NULL)
		maybe_spawn_worker(de->d_name);

	closedir(dir);
}

int main(void)
{
	int inot_fd = inotify_init1(IN_CLOEXEC);
	char buf[4096];

	if (inot_fd >= 0)
		inotify_add_watch(inot_fd, "/dev", IN_CREATE | IN_ATTRIB);

	ALOGI("Started watching /dev for MHI Sahara/EFS nodes");

	for (;;) {
		struct pollfd pfd = {
			.fd = inot_fd,
			.events = POLLIN,
		};

		scan_dev_dir();

		if (inot_fd < 0) {
			usleep(250000);
			continue;
		}

		if (poll(&pfd, 1, 500) > 0 && (pfd.revents & POLLIN)) {
			ssize_t n = read(inot_fd, buf, sizeof(buf));
			(void)n;
		}
	}

	return 0;
}
