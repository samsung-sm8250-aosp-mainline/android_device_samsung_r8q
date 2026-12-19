// SPDX-License-Identifier: Apache-2.0

#define LOG_TAG "sdx55_sahara"

#include <arpa/inet.h>
#include <dirent.h>
#include <endian.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <linux/qrtr.h>
#include <poll.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/inotify.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

#ifdef __ANDROID__
#include <log/log.h>
#include <sys/system_properties.h>
#else
#define ALOGI(...) do { printf("I " LOG_TAG ": " __VA_ARGS__); putchar('\n'); } while (0)
#define ALOGW(...) do { printf("W " LOG_TAG ": " __VA_ARGS__); putchar('\n'); } while (0)
#define ALOGE(...) do { fprintf(stderr, "E " LOG_TAG ": " __VA_ARGS__); putc('\n', stderr); } while (0)
static inline int __system_property_set(const char *k, const char *v)
{
	(void)k;
	(void)v;
	return 0;
}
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

/*
 * SDX55M QRTR TFTP server (service 4096, version 3, instance 0) and
 * QMI UIM SIM hot-swap wake-up helper.
 *
 * SDX55M is an external PCIe/MHI modem (not a remoteproc), so it queries
 * QRTR TFTP service 4096 with version 3 to load RF drivers from
 * /readonly/firmware/image/modem_pr/... and store scratch state under
 * /readwrite/. Serving (4096, 3, 0) from sdx55_sahara guarantees the service
 * is ready before Sahara finishes uploading qdsp6sw.mbn.
 */

#define SDX55_TFTP_QRTR_SERVICE		4096U
#define SDX55_TFTP_QRTR_INSTANCE	3U /* version=3, instance=0 */
#define SDX55_TFTP_RO_PREFIX		"/readonly/firmware/image/"
#define SDX55_TFTP_RW_PREFIX		"/readwrite/"
#define SDX55_TFTP_RO_ROOT		"/vendor/firmware-modem/image"
#define SDX55_TFTP_RO_FALLBACK		"/vendor/firmware"
#define SDX55_TFTP_RW_ROOT		"/data/vendor/sdx55_tftp"

#define TFTP_OP_RRQ			1U
#define TFTP_OP_WRQ			2U
#define TFTP_OP_DATA			3U
#define TFTP_OP_ACK			4U
#define TFTP_OP_ERROR			5U
#define TFTP_OP_OACK			6U

#define TFTP_ERR_UNDEF			0U
#define TFTP_ERR_NOT_FOUND		1U
#define TFTP_ERR_ACCESS			2U
#define TFTP_ERR_ILLEGAL_OP		4U
#define TFTP_ERR_BAD_OPT		8U

#define TFTP_DEFAULT_BLKSIZE		512U
#define TFTP_MAX_BLKSIZE		32768U
#define TFTP_DEFAULT_TIMEOUT_MS		5000U

#define QMI_DMS_QRTR_SERVICE		2U
#define QMI_DMS_GET_DEVICE_SERIAL_NUM	0x0025U
#define QMI_DMS_BIND_SUBSCRIPTION	0x0054U
#define QMI_DMS_SUB_PRIMARY		1U
#define QMI_DMS_SUB_SECONDARY		2U

#define QMI_UIM_QRTR_SERVICE		11U
#define QMI_UIM_GET_SLOTS_STATUS	0x0047U
#define QMI_UIM_SWITCH_SLOT_EXT		0x0062U
#define QMI_UIM_POWER_DOWN		0x0030U
#define QMI_UIM_POWER_UP		0x0031U

struct tftp_request {
	struct sockaddr_qrtr peer;
	uint16_t op;
	char filename[PATH_MAX];
	bool has_blksize;
	uint32_t blksize;
	bool has_tsize;
	uint64_t tsize;
	bool has_timeoutms;
	uint32_t timeoutms;
	bool has_rsize;
	uint64_t rsize;
	bool has_seek;
	uint64_t seek;
	bool has_wsize;
};

static int qrtr_open_bound(struct sockaddr_qrtr *out_addr)
{
	struct sockaddr_qrtr addr;
	socklen_t sl = sizeof(addr);
	int fd;

	/*
	 * Linux af_qrtr auto-binds the socket to (local_nid, ephemeral_port)
	 * inside socket(). Calling bind() with sq_node=0/sq_port=0 fails with
	 * EINVAL once qrtr-cfg has configured the local node ID.
	 */
	fd = socket(AF_QIPCRTR, SOCK_DGRAM | SOCK_CLOEXEC, 0);
	if (fd < 0)
		return -1;

	memset(&addr, 0, sizeof(addr));
	if (getsockname(fd, (struct sockaddr *)&addr, &sl) < 0) {
		close(fd);
		return -1;
	}

	if (out_addr)
		*out_addr = addr;

	return fd;
}

static int qrtr_wait_open(struct sockaddr_qrtr *out_addr)
{
	int tries;

	for (tries = 0; tries < 150; tries++) {
		struct sockaddr_qrtr addr;
		int fd = qrtr_open_bound(&addr);

		if (fd >= 0) {
			if (addr.sq_node != 0 && addr.sq_node != 0xffffffffU) {
				if (out_addr)
					*out_addr = addr;
				return fd;
			}
			close(fd);
		}
		usleep(200000);
	}

	return -1;
}

static bool tftp_path_is_safe(const char *rel)
{
	const char *p = rel;

	if (!rel || rel[0] == '\0' || rel[0] == '/')
		return false;

	while (*p) {
		if (p[0] == '.' && p[1] == '.' &&
		    (p[2] == '/' || p[2] == '\0'))
			return false;
		p = strchr(p, '/');
		if (!p)
			break;
		p++;
	}

	return true;
}

static void mkdir_p(const char *dir_path)
{
	char tmp[PATH_MAX];
	char *p;

	if (snprintf(tmp, sizeof(tmp), "%s", dir_path) >= (int)sizeof(tmp))
		return;

	for (p = tmp + 1; *p; p++) {
		if (*p == '/') {
			*p = '\0';
			mkdir(tmp, 0770);
			*p = '/';
		}
	}
	mkdir(tmp, 0770);
}

static void mkdir_parent(const char *file_path)
{
	char tmp[PATH_MAX];
	char *slash;

	if (snprintf(tmp, sizeof(tmp), "%s", file_path) >= (int)sizeof(tmp))
		return;

	slash = strrchr(tmp, '/');
	if (slash && slash != tmp) {
		*slash = '\0';
		mkdir_p(tmp);
	}
}

static int tftp_open_path(const char *filename, bool is_write,
			  char *resolved, size_t resolved_sz)
{
	size_t ro_len = strlen(SDX55_TFTP_RO_PREFIX);
	size_t rw_len = strlen(SDX55_TFTP_RW_PREFIX);

	if (strncmp(filename, SDX55_TFTP_RO_PREFIX, ro_len) == 0) {
		const char *rel = filename + ro_len;
		int fd;

		if (is_write || !tftp_path_is_safe(rel)) {
			errno = EACCES;
			return -1;
		}

		if (snprintf(resolved, resolved_sz, "%s/%s",
			     SDX55_TFTP_RO_ROOT, rel) < (int)resolved_sz) {
			fd = open(resolved, O_RDONLY | O_CLOEXEC);
			if (fd >= 0)
				return fd;
		}

		if (snprintf(resolved, resolved_sz, "%s/%s",
			     SDX55_TFTP_RO_FALLBACK, rel) < (int)resolved_sz) {
			fd = open(resolved, O_RDONLY | O_CLOEXEC);
			if (fd >= 0)
				return fd;
		}

		errno = ENOENT;
		return -1;
	}

	if (strncmp(filename, SDX55_TFTP_RW_PREFIX, rw_len) == 0) {
		const char *rel = filename + rw_len;

		if (!tftp_path_is_safe(rel)) {
			errno = EACCES;
			return -1;
		}

		if (snprintf(resolved, resolved_sz, "%s/%s",
			     SDX55_TFTP_RW_ROOT, rel) >= (int)resolved_sz) {
			errno = ENAMETOOLONG;
			return -1;
		}

		if (is_write) {
			mkdir_parent(resolved);
			return open(resolved,
				    O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC,
				    0660);
		}
		return open(resolved, O_RDONLY | O_CLOEXEC);
	}

	errno = EACCES;
	return -1;
}

static void tftp_send_error(int fd, const struct sockaddr_qrtr *peer,
			    uint16_t code, const char *msg)
{
	uint8_t pkt[256];
	size_t mlen = strlen(msg);

	if (mlen > sizeof(pkt) - 5)
		mlen = sizeof(pkt) - 5;

	pkt[0] = 0;
	pkt[1] = TFTP_OP_ERROR;
	pkt[2] = (uint8_t)(code >> 8);
	pkt[3] = (uint8_t)(code & 0xff);
	memcpy(pkt + 4, msg, mlen);
	pkt[4 + mlen] = '\0';

	sendto(fd, pkt, 5 + mlen, 0,
	       (const struct sockaddr *)peer, sizeof(*peer));
}

static void tftp_send_ack(int fd, const struct sockaddr_qrtr *peer,
			  uint16_t block)
{
	uint8_t pkt[4] = {
		0, TFTP_OP_ACK,
		(uint8_t)(block >> 8),
		(uint8_t)(block & 0xff),
	};

	sendto(fd, pkt, sizeof(pkt), 0,
	       (const struct sockaddr *)peer, sizeof(*peer));
}

static size_t tftp_append_opt(uint8_t *buf, size_t off, size_t max_sz,
			      const char *key, const char *val)
{
	size_t klen = strlen(key) + 1;
	size_t vlen = strlen(val) + 1;

	if (off + klen + vlen > max_sz)
		return off;

	memcpy(buf + off, key, klen);
	off += klen;
	memcpy(buf + off, val, vlen);
	off += vlen;
	return off;
}

static int tftp_recv_from_peer(int fd, const struct sockaddr_qrtr *peer,
			       uint8_t *buf, size_t buf_sz)
{
	for (;;) {
		struct sockaddr_qrtr src;
		socklen_t sl = sizeof(src);
		ssize_t n = recvfrom(fd, buf, buf_sz, 0,
				     (struct sockaddr *)&src, &sl);

		if (n < 0) {
			if (errno == EINTR)
				continue;
			return -1;
		}

		if (src.sq_port == QRTR_PORT_CTRL) {
			if ((size_t)n >= sizeof(struct qrtr_ctrl_pkt)) {
				const struct qrtr_ctrl_pkt *ctrl =
					(const struct qrtr_ctrl_pkt *)buf;
				uint32_t cmd = le32toh(ctrl->cmd);

				if (cmd == QRTR_TYPE_DEL_CLIENT &&
				    le32toh(ctrl->client.node) == peer->sq_node &&
				    le32toh(ctrl->client.port) == peer->sq_port)
					return 0;
				if (cmd == QRTR_TYPE_BYE &&
				    le32toh(ctrl->client.node) == peer->sq_node)
					return 0;
			}
			continue;
		}

		if (src.sq_node != peer->sq_node || src.sq_port != peer->sq_port)
			continue;

		return (int)n;
	}
}

static bool tftp_wait_ack(int fd, const struct sockaddr_qrtr *peer,
			  uint16_t expected_block, const uint8_t *retry_pkt,
			  size_t retry_len)
{
	uint8_t rx[512];
	int tries;

	for (tries = 0; tries < 4; tries++) {
		int n = tftp_recv_from_peer(fd, peer, rx, sizeof(rx));

		if (n == 0)
			return false;
		if (n < 0) {
			if ((errno == EAGAIN || errno == EWOULDBLOCK) &&
			    retry_pkt && tries < 3) {
				sendto(fd, retry_pkt, retry_len, 0,
				       (const struct sockaddr *)peer,
				       sizeof(*peer));
				continue;
			}
			return false;
		}
		if (n < 4)
			continue;

		uint16_t op = ((uint16_t)rx[0] << 8) | rx[1];
		uint16_t blk = ((uint16_t)rx[2] << 8) | rx[3];

		if (op == TFTP_OP_ERROR)
			return false;
		if (op == TFTP_OP_ACK && blk == expected_block)
			return true;
	}

	return false;
}

static size_t tftp_build_oack(const struct tftp_request *req,
			      uint64_t file_size, uint64_t rsize_val,
			      uint8_t *out, size_t out_sz)
{
	size_t off = 2;
	char num[32];

	out[0] = 0;
	out[1] = TFTP_OP_OACK;

	if (req->has_blksize) {
		snprintf(num, sizeof(num), "%u", req->blksize);
		off = tftp_append_opt(out, off, out_sz, "blksize", num);
	}
	if (req->has_tsize) {
		snprintf(num, sizeof(num), "%llu",
			 (unsigned long long)(req->op == TFTP_OP_RRQ ?
					      file_size : req->tsize));
		off = tftp_append_opt(out, off, out_sz, "tsize", num);
	}
	if (req->has_timeoutms) {
		snprintf(num, sizeof(num), "%u", req->timeoutms);
		off = tftp_append_opt(out, off, out_sz, "timeoutms", num);
	}
	if (req->has_rsize && req->op == TFTP_OP_RRQ) {
		snprintf(num, sizeof(num), "%llu",
			 (unsigned long long)rsize_val);
		off = tftp_append_opt(out, off, out_sz, "rsize", num);
	}
	if (req->has_seek && req->op == TFTP_OP_RRQ) {
		snprintf(num, sizeof(num), "%llu",
			 (unsigned long long)req->seek);
		off = tftp_append_opt(out, off, out_sz, "seek", num);
	}
	if (req->has_wsize) {
		off = tftp_append_opt(out, off, out_sz, "wsize", "1");
	}

	return off;
}

static void *tftp_xfer_worker(void *arg)
{
	struct tftp_request *req = arg;
	char resolved[PATH_MAX];
	int xfer_fd = -1;
	int file_fd = -1;
	uint8_t *pkt_buf = NULL;
	struct timeval tv;

	xfer_fd = qrtr_open_bound(NULL);
	if (xfer_fd < 0)
		goto out;

	tv.tv_sec = (time_t)(req->timeoutms / 1000U);
	tv.tv_usec = (suseconds_t)((req->timeoutms % 1000U) * 1000U);
	if (tv.tv_sec == 0 && tv.tv_usec < 500000)
		tv.tv_usec = 500000;
	setsockopt(xfer_fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

	file_fd = tftp_open_path(req->filename, req->op == TFTP_OP_WRQ,
				 resolved, sizeof(resolved));
	if (file_fd < 0) {
		uint16_t err_code = (errno == EACCES) ?
			TFTP_ERR_ACCESS : TFTP_ERR_NOT_FOUND;
		tftp_send_error(xfer_fd, &req->peer, err_code,
				strerror(errno));
		goto out;
	}

	pkt_buf = malloc(req->blksize + 4U);
	if (!pkt_buf) {
		tftp_send_error(xfer_fd, &req->peer, TFTP_ERR_UNDEF,
				"out of memory");
		goto out;
	}

	if (req->op == TFTP_OP_RRQ) {
		struct stat st;
		uint64_t file_size, remaining, pos;
		uint16_t block = 1;
		bool any_opt = req->has_blksize || req->has_tsize ||
			req->has_timeoutms || req->has_rsize ||
			req->has_seek || req->has_wsize;

		if (fstat(file_fd, &st) < 0 || st.st_size < 0) {
			tftp_send_error(xfer_fd, &req->peer, TFTP_ERR_UNDEF,
					"stat failed");
			goto out;
		}
		file_size = (uint64_t)st.st_size;

		if (req->seek > file_size) {
			tftp_send_error(xfer_fd, &req->peer, TFTP_ERR_BAD_OPT,
					"seek beyond EOF");
			goto out;
		}

		remaining = file_size - req->seek;
		if (req->has_rsize && req->rsize < remaining)
			remaining = req->rsize;

		ALOGI("TFTP RRQ %s -> %s (size=%llu seek=%llu rsize=%llu blk=%u)",
		      req->filename, resolved, (unsigned long long)file_size,
		      (unsigned long long)req->seek,
		      (unsigned long long)(req->has_rsize ? remaining : 0ULL),
		      req->blksize);

		if (any_opt) {
			uint8_t oack[512];
			size_t olen = tftp_build_oack(req, file_size, remaining,
						      oack, sizeof(oack));

			if (sendto(xfer_fd, oack, olen, 0,
				   (const struct sockaddr *)&req->peer,
				   sizeof(req->peer)) < 0)
				goto out;

			if (!tftp_wait_ack(xfer_fd, &req->peer, 0, oack, olen))
				goto out;
		}

		pos = req->seek;
		for (;;) {
			size_t want = remaining > req->blksize ?
				req->blksize : (size_t)remaining;
			ssize_t rd = 0;

			if (want > 0) {
				rd = pread(file_fd, pkt_buf + 4, want,
					   (off_t)pos);
				if (rd < 0) {
					tftp_send_error(xfer_fd, &req->peer,
							TFTP_ERR_UNDEF,
							"read failed");
					break;
				}
			}

			pkt_buf[0] = 0;
			pkt_buf[1] = TFTP_OP_DATA;
			pkt_buf[2] = (uint8_t)(block >> 8);
			pkt_buf[3] = (uint8_t)(block & 0xff);

			if (sendto(xfer_fd, pkt_buf, (size_t)rd + 4U, 0,
				   (const struct sockaddr *)&req->peer,
				   sizeof(req->peer)) < 0)
				break;

			if (!tftp_wait_ack(xfer_fd, &req->peer, block,
					   pkt_buf, (size_t)rd + 4U))
				break;

			pos += (uint64_t)rd;
			remaining -= (uint64_t)rd;
			block++;

			if ((size_t)rd < req->blksize)
				break;
		}
	} else {
		uint16_t expected = 1;
		bool any_opt = req->has_blksize || req->has_tsize ||
			req->has_timeoutms || req->has_wsize;

		ALOGI("TFTP WRQ %s -> %s (blk=%u)", req->filename, resolved,
		      req->blksize);

		if (any_opt) {
			uint8_t oack[512];
			size_t olen = tftp_build_oack(req, 0, 0,
						      oack, sizeof(oack));

			if (sendto(xfer_fd, oack, olen, 0,
				   (const struct sockaddr *)&req->peer,
				   sizeof(req->peer)) < 0)
				goto out;
		} else {
			tftp_send_ack(xfer_fd, &req->peer, 0);
		}

		for (;;) {
			int n = tftp_recv_from_peer(xfer_fd, &req->peer,
						    pkt_buf,
						    req->blksize + 4U);
			if (n < 4)
				break;

			uint16_t op = ((uint16_t)pkt_buf[0] << 8) | pkt_buf[1];
			uint16_t blk = ((uint16_t)pkt_buf[2] << 8) | pkt_buf[3];
			size_t dlen = (size_t)n - 4U;

			if (op != TFTP_OP_DATA)
				break;

			if (blk != expected) {
				if (blk == (uint16_t)(expected - 1U))
					tftp_send_ack(xfer_fd, &req->peer, blk);
				continue;
			}

			if (dlen > 0 && write_exact(file_fd, pkt_buf + 4, dlen) < 0) {
				tftp_send_error(xfer_fd, &req->peer,
						TFTP_ERR_UNDEF, "write failed");
				break;
			}

			tftp_send_ack(xfer_fd, &req->peer, blk);
			expected++;

			if (dlen < req->blksize) {
				fsync(file_fd);
				break;
			}
		}
	}

out:
	free(pkt_buf);
	if (file_fd >= 0)
		close(file_fd);
	if (xfer_fd >= 0)
		close(xfer_fd);
	free(req);
	return NULL;
}

static bool tftp_parse_request(const uint8_t *buf, size_t len,
			       const struct sockaddr_qrtr *peer,
			       struct tftp_request *req)
{
	size_t pos = 2;
	size_t slen;
	const char *mode;

	memset(req, 0, sizeof(*req));
	req->peer = *peer;
	req->op = ((uint16_t)buf[0] << 8) | buf[1];
	req->blksize = TFTP_DEFAULT_BLKSIZE;
	req->timeoutms = TFTP_DEFAULT_TIMEOUT_MS;

	if (pos >= len)
		return false;
	slen = strnlen((const char *)buf + pos, len - pos);
	if (pos + slen >= len || slen == 0 || slen >= sizeof(req->filename))
		return false;
	memcpy(req->filename, buf + pos, slen + 1);
	pos += slen + 1;

	if (pos >= len)
		return false;
	slen = strnlen((const char *)buf + pos, len - pos);
	if (pos + slen >= len)
		return false;
	mode = (const char *)buf + pos;
	if (strcasecmp(mode, "octet") != 0)
		return false;
	pos += slen + 1;

	while (pos < len) {
		const char *opt, *val;
		size_t olen, vlen;

		olen = strnlen((const char *)buf + pos, len - pos);
		if (pos + olen >= len || olen == 0)
			return false;
		opt = (const char *)buf + pos;
		pos += olen + 1;

		if (pos >= len)
			return false;
		vlen = strnlen((const char *)buf + pos, len - pos);
		if (pos + vlen >= len)
			return false;
		val = (const char *)buf + pos;
		pos += vlen + 1;

		if (strcasecmp(opt, "blksize") == 0) {
			unsigned long v = strtoul(val, NULL, 10);
			if (v < 8UL)
				v = 8UL;
			if (v > TFTP_MAX_BLKSIZE)
				v = TFTP_MAX_BLKSIZE;
			req->has_blksize = true;
			req->blksize = (uint32_t)v;
		} else if (strcasecmp(opt, "tsize") == 0) {
			req->has_tsize = true;
			req->tsize = strtoull(val, NULL, 10);
		} else if (strcasecmp(opt, "timeoutms") == 0) {
			unsigned long v = strtoul(val, NULL, 10);
			if (v < 10UL)
				v = 10UL;
			if (v > 10000UL)
				v = 10000UL;
			req->has_timeoutms = true;
			req->timeoutms = (uint32_t)v;
		} else if (strcasecmp(opt, "rsize") == 0) {
			unsigned long long v = strtoull(val, NULL, 10);
			if (v > 0ULL) {
				req->has_rsize = true;
				req->rsize = (uint64_t)v;
			}
		} else if (strcasecmp(opt, "seek") == 0) {
			req->has_seek = true;
			req->seek = strtoull(val, NULL, 10);
		} else if (strcasecmp(opt, "wsize") == 0) {
			req->has_wsize = true;
		}
	}

	return true;
}

static void *sdx55_tftp_thread(void *arg)
{
	struct sockaddr_qrtr me, ctrl_dst;
	struct qrtr_ctrl_pkt pub;
	uint8_t buf[2048];
	int fd;

	(void)arg;

	fd = qrtr_wait_open(&me);
	if (fd < 0) {
		ALOGE("TFTP: failed to open QRTR socket: %s", strerror(errno));
		return NULL;
	}

	memset(&pub, 0, sizeof(pub));
	pub.cmd = htole32(QRTR_TYPE_NEW_SERVER);
	pub.server.service = htole32(SDX55_TFTP_QRTR_SERVICE);
	pub.server.instance = htole32(SDX55_TFTP_QRTR_INSTANCE);
	pub.server.node = htole32(me.sq_node);
	pub.server.port = htole32(me.sq_port);

	memset(&ctrl_dst, 0, sizeof(ctrl_dst));
	ctrl_dst.sq_family = AF_QIPCRTR;
	ctrl_dst.sq_node = me.sq_node;
	ctrl_dst.sq_port = QRTR_PORT_CTRL;

	{
		int tries;
		bool published = false;

		for (tries = 0; tries < 50; tries++) {
			if (sendto(fd, &pub, sizeof(pub), 0,
				   (struct sockaddr *)&ctrl_dst,
				   sizeof(ctrl_dst)) >= 0) {
				published = true;
				break;
			}
			usleep(200000);
		}
		if (!published) {
			ALOGE("TFTP: failed to publish service %u:%u: %s",
			      SDX55_TFTP_QRTR_SERVICE, SDX55_TFTP_QRTR_INSTANCE,
			      strerror(errno));
			close(fd);
			return NULL;
		}
	}

	{
		socklen_t sl = sizeof(me);
		getsockname(fd, (struct sockaddr *)&me, &sl);
	}

	ALOGI("TFTP: published QRTR service %u instance %u on %u:%u",
	      SDX55_TFTP_QRTR_SERVICE, SDX55_TFTP_QRTR_INSTANCE,
	      me.sq_node, me.sq_port);

	for (;;) {
		struct sockaddr_qrtr peer;
		socklen_t peer_len = sizeof(peer);
		ssize_t n = recvfrom(fd, buf, sizeof(buf), 0,
				     (struct sockaddr *)&peer, &peer_len);

		if (n < 0) {
			if (errno == EINTR)
				continue;
			ALOGE("TFTP: recvfrom failed: %s", strerror(errno));
			usleep(100000);
			continue;
		}

		if (peer.sq_port == QRTR_PORT_CTRL || n < 4)
			continue;

		uint16_t op = ((uint16_t)buf[0] << 8) | buf[1];
		if (op != TFTP_OP_RRQ && op != TFTP_OP_WRQ) {
			tftp_send_error(fd, &peer, TFTP_ERR_ILLEGAL_OP,
					"expected RRQ or WRQ");
			continue;
		}

		struct tftp_request *req = malloc(sizeof(*req));
		if (!req)
			continue;

		if (!tftp_parse_request(buf, (size_t)n, &peer, req)) {
			free(req);
			tftp_send_error(fd, &peer, TFTP_ERR_BAD_OPT,
					"malformed request");
			continue;
		}

		pthread_t tid;
		pthread_attr_t attr;
		pthread_attr_init(&attr);
		pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
		if (pthread_create(&tid, &attr, tftp_xfer_worker, req) != 0)
			free(req);
		pthread_attr_destroy(&attr);
	}

	return NULL;
}

static int qmi_uim_txn(int fd, uint32_t node, uint32_t port, uint16_t msgid,
		       const uint8_t *tlvs, uint16_t tlv_len,
		       uint8_t *resp, size_t resp_sz)
{
	static uint16_t next_txn = 1;
	uint8_t req[64];
	uint16_t my_txn = next_txn++;
	struct sockaddr_qrtr dst;
	int tries;

	if (7U + tlv_len > sizeof(req))
		return -1;
	if (next_txn == 0)
		next_txn = 1;

	req[0] = 0x00;
	req[1] = (uint8_t)(my_txn & 0xff);
	req[2] = (uint8_t)(my_txn >> 8);
	req[3] = (uint8_t)(msgid & 0xff);
	req[4] = (uint8_t)(msgid >> 8);
	req[5] = (uint8_t)(tlv_len & 0xff);
	req[6] = (uint8_t)(tlv_len >> 8);
	if (tlv_len > 0)
		memcpy(req + 7, tlvs, tlv_len);

	memset(&dst, 0, sizeof(dst));
	dst.sq_family = AF_QIPCRTR;
	dst.sq_node = node;
	dst.sq_port = port;

	if (sendto(fd, req, 7U + tlv_len, 0,
		   (struct sockaddr *)&dst, sizeof(dst)) < 0)
		return -1;

	for (tries = 0; tries < 8; tries++) {
		ssize_t n = recvfrom(fd, resp, resp_sz, 0, NULL, NULL);
		if (n < 0)
			return -1;
		if (n >= 7 && resp[0] == 0x02 &&
		    (uint16_t)(resp[1] | ((uint16_t)resp[2] << 8)) == my_txn)
			return (int)n;
	}

	return -1;
}

/* Return a TLV only from a complete, successful QMI response. */
static const uint8_t *uim_tlv(const uint8_t *buf, int n, uint8_t type, int *size)
{
	const uint8_t *value = NULL;
	bool success = false;
	int off = 7;

	if (n < off || n - off != (buf[5] | (buf[6] << 8)))
		return NULL;
	while (off + 3 <= n) {
		int len = buf[off + 1] | (buf[off + 2] << 8);
		uint8_t tag = buf[off];

		off += 3;
		if (len > n - off)
			return NULL;
		if (tag == 2)
			success = len == 4 && !buf[off] && !buf[off + 1];
		if (tag == type) {
			value = buf + off;
			*size = len;
		}
		off += len;
	}
	return success && off == n ? value : NULL;
}

static bool uim_command(int fd, uint32_t node, uint32_t port, uint16_t id,
			const uint8_t *data, uint16_t len)
{
	uint8_t resp[128];
	int size;
	int n = qmi_uim_txn(fd, node, port, id, data, len, resp, sizeof(resp));

	return uim_tlv(resp, n, 2, &size) != NULL;
}

/* Physical slots are one-based. Never log or retain the ICCID. */
struct uim_slots {
	int count;
	int primary;
	bool present[2];
};

static bool uim_read_slots(int fd, uint32_t node, uint32_t port, struct uim_slots *slots)
{
	uint8_t resp[1024];
	int len, n = qmi_uim_txn(fd, node, port, QMI_UIM_GET_SLOTS_STATUS,
				 NULL, 0, resp, sizeof(resp));
	const uint8_t *p = uim_tlv(resp, n, 0x10, &len);

	if (!p || len < 1 || !p[0] || p[0] > 2)
		return false;
	*slots = (struct uim_slots){ .count = *p++ };
	len--;
	for (int i = 0; i < slots->count; i++) {
		if (len < 10 || p[9] > len - 10)
			return false;
		if (p[4] == 1 && p[8] == 1) {
			if (slots->primary)
				return false;
			slots->primary = i + 1;
		}
		slots->present[i] = p[0] == 2 || p[9] != 0;
		len -= 10 + p[9];
		p += 10 + p[9];
	}
	return slots->primary != 0;
}

static bool uim_map_primary(int fd, uint32_t node, uint32_t port, int primary)
{
	/* SWITCH_SLOT_EXT takes a physical slot for each logical slot. */
	const uint8_t map[] = { 1, 9, 0, 2, primary, 0, 0, 0, 3 - primary, 0, 0, 0 };
	struct uim_slots slots;

	if (!uim_command(fd, node, port, QMI_UIM_SWITCH_SLOT_EXT, map, sizeof(map)))
		return false;
	for (int i = 0; i < 10; i++) {
		usleep(100000);
		if (uim_read_slots(fd, node, port, &slots) && slots.primary == primary)
			return true;
	}
	return false;
}

static bool uim_probe_primary(int fd, uint32_t node, uint32_t port, int primary,
			      struct uim_slots *slots)
{
	/* POWER_UP addresses logical slot 1 even when the tray uses SIM 2. */
	const uint8_t down[] = { 1, 1, 0, 1 };
	const uint8_t up[] = { 1, 1, 0, 1, 0x10, 1, 0, 1 };

	if (!uim_read_slots(fd, node, port, slots) || slots->primary != primary)
		return false;
	if (slots->present[primary - 1])
		return true;

	uim_command(fd, node, port, QMI_UIM_POWER_DOWN, down, sizeof(down));
	usleep(300000);
	if (!uim_command(fd, node, port, QMI_UIM_POWER_UP, up, sizeof(up)) &&
	    !uim_command(fd, node, port, QMI_UIM_POWER_UP, up, sizeof(up)))
		return false;

	/* Allow the ATR and card application discovery to complete. */
	for (int i = 0; i < 10; i++) {
		usleep(150000);
		if (!uim_read_slots(fd, node, port, slots) || slots->primary != primary)
			return false;
		if (slots->present[primary - 1])
			break;
	}
	return true;
}

static void sdx55_uim_powerup_slots(uint32_t node, uint32_t port)
{
	struct timeval tv = { .tv_sec = 3 };
	struct uim_slots slots;
	int fd, first, other;

	usleep(200000);
	fd = qrtr_open_bound(NULL);
	if (fd < 0)
		return;
	if (setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv)) < 0 ||
	    !uim_read_slots(fd, node, port, &slots))
		goto out;

	first = slots.primary;
	if (slots.present[first - 1])
		goto out;
	other = 3 - first;
	if (!slots.present[other - 1] &&
	    !uim_probe_primary(fd, node, port, first, &slots))
		goto out;
	if (slots.present[first - 1]) {
		if (first == 2)
			goto redetect;
		goto out;
	}
	if (slots.count != 2)
		goto out;

#ifdef __ANDROID__
	/* The QRTR service can appear before early-boot reads factory.prop. */
	char count[PROP_VALUE_MAX] = { 0 };
	for (int i = 0; i < 25; i++) {
		if (__system_property_get("vendor.r8q.modem.simslotcount", count))
			break;
		usleep(200000);
	}
	if (strcmp(count, "2"))
		goto out;
#endif

	/* ModemManager may have selected a card while we were waiting. */
	if (!uim_read_slots(fd, node, port, &slots) || slots.count != 2 ||
	    slots.primary != first || slots.present[first - 1])
		goto out;
	if (!uim_map_primary(fd, node, port, other))
		goto out;
	if (uim_probe_primary(fd, node, port, other, &slots) && slots.present[other - 1])
		goto redetect;

	/* Do not undo a concurrent selection or move a newly detected card. */
	if (uim_read_slots(fd, node, port, &slots) && slots.primary == other &&
	    !slots.present[other - 1] && !uim_map_primary(fd, node, port, first))
		ALOGW("UIM: could not restore physical slot %d", first);
	goto out;

redetect:
	ALOGI("UIM: detected SIM in physical slot %d", slots.primary);
	/* Discard a cached sim-missing result from the initial scan. */
	__system_property_set("vendor.r8q.modem.uim_ready", "1");
out:
	close(fd);
}

static bool qmi_dms_parse_imei(const uint8_t *resp, int resp_len,
			       char *imei_out, size_t imei_sz,
			       char *sv_out, size_t sv_sz)
{
	int off = 7;
	uint16_t msg_len;
	bool got_imei = false;

	if (resp_len < 7)
		return false;

	msg_len = (uint16_t)(resp[5] | ((uint16_t)resp[6] << 8));
	while (off + 3 <= resp_len && off < 7 + msg_len) {
		uint8_t type = resp[off];
		uint16_t len = (uint16_t)(resp[off + 1] |
					  ((uint16_t)resp[off + 2] << 8));
		off += 3;
		if (off + len > resp_len)
			break;

		/* TLV 0x02: Result Code */
		if (type == 0x02 && len >= 4) {
			uint16_t res = (uint16_t)(resp[off] |
						  ((uint16_t)resp[off + 1] << 8));
			if (res != 0)
				return false;
		} else if (type == 0x11 && len > 0 && len < imei_sz) {
			/* TLV 0x11: IMEI string */
			memcpy(imei_out, resp + off, len);
			imei_out[len] = '\0';
			got_imei = true;
		} else if (type == 0x13 && sv_out && sv_sz >= 3 && len > 0) {
			/* TLV 0x13: IMEI SV */
			if (len == 1) {
				sv_out[0] = '0';
				sv_out[1] = (char)resp[off];
				sv_out[2] = '\0';
			} else {
				size_t copy = len < sv_sz - 1 ? len : sv_sz - 1;
				memcpy(sv_out, resp + off, copy);
				sv_out[copy] = '\0';
			}
		}

		off += len;
	}

	return got_imei;
}

static bool qmi_dms_bind_sub(int fd, uint32_t node, uint32_t port, uint32_t sub)
{
	uint8_t req[7] = {
		0x01, 0x04, 0x00,
		(uint8_t)(sub & 0xff), (uint8_t)((sub >> 8) & 0xff),
		(uint8_t)((sub >> 16) & 0xff), (uint8_t)((sub >> 24) & 0xff),
	};
	uint8_t resp[128];
	int n = qmi_uim_txn(fd, node, port, QMI_DMS_BIND_SUBSCRIPTION,
			    req, sizeof(req), resp, sizeof(resp));

	if (n < 14)
		return false;
	return (resp[7] == 0x02 && resp[10] == 0x00 && resp[11] == 0x00);
}

static void sdx55_dms_read_imeis(uint32_t node, uint32_t port)
{
	uint8_t resp[512];
	struct timeval tv = { .tv_sec = 3, .tv_usec = 0 };
	char imei1[32] = { 0 };
	char imei2[32] = { 0 };
	char sv[8] = "01";
	int fd, n;

	fd = qrtr_open_bound(NULL);
	if (fd < 0)
		return;
	setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

	if (qmi_dms_bind_sub(fd, node, port, QMI_DMS_SUB_PRIMARY)) {
		n = qmi_uim_txn(fd, node, port, QMI_DMS_GET_DEVICE_SERIAL_NUM,
				NULL, 0, resp, sizeof(resp));
		if (n > 0 && qmi_dms_parse_imei(resp, n, imei1, sizeof(imei1),
						sv, sizeof(sv))) {
			ALOGI("DMS: IMEI1=%s SV=%s", imei1, sv);
			__system_property_set("vendor.r8q.modem.imei1", imei1);
			__system_property_set("vendor.r8q.modem.imeisv", sv);
		}
	}

	if (qmi_dms_bind_sub(fd, node, port, QMI_DMS_SUB_SECONDARY)) {
		n = qmi_uim_txn(fd, node, port, QMI_DMS_GET_DEVICE_SERIAL_NUM,
				NULL, 0, resp, sizeof(resp));
		if (n > 0 && qmi_dms_parse_imei(resp, n, imei2, sizeof(imei2),
						NULL, 0) &&
		    strcmp(imei1, imei2) != 0) {
			ALOGI("DMS: IMEI2=%s", imei2);
			__system_property_set("vendor.r8q.modem.imei2", imei2);
		}
		/* Restore primary binding for this client before closing */
		qmi_dms_bind_sub(fd, node, port, QMI_DMS_SUB_PRIMARY);
	}

	close(fd);
}

static void *sdx55_uim_thread(void *arg)
{
	struct sockaddr_qrtr me, ctrl_dst;
	struct qrtr_ctrl_pkt lookup;
	int fd;

	(void)arg;

	fd = qrtr_wait_open(&me);
	if (fd < 0) {
		ALOGE("UIM: failed to open QRTR socket: %s", strerror(errno));
		return NULL;
	}

	memset(&lookup, 0, sizeof(lookup));
	lookup.cmd = htole32(QRTR_TYPE_NEW_LOOKUP);
	lookup.server.service = htole32(QMI_UIM_QRTR_SERVICE);

	memset(&ctrl_dst, 0, sizeof(ctrl_dst));
	ctrl_dst.sq_family = AF_QIPCRTR;
	ctrl_dst.sq_node = me.sq_node;
	ctrl_dst.sq_port = QRTR_PORT_CTRL;

	{
		int tries;
		bool registered = false;

		for (tries = 0; tries < 50; tries++) {
			if (sendto(fd, &lookup, sizeof(lookup), 0,
				   (struct sockaddr *)&ctrl_dst,
				   sizeof(ctrl_dst)) >= 0) {
				registered = true;
				break;
			}
			usleep(200000);
		}
		if (!registered) {
			ALOGE("UIM: failed to register QRTR lookup: %s",
			      strerror(errno));
			close(fd);
			return NULL;
		}
	}

	/* Also watch QMI DMS (service 2) to read IMEI 1 and IMEI 2 */
	lookup.server.service = htole32(QMI_DMS_QRTR_SERVICE);
	if (sendto(fd, &lookup, sizeof(lookup), 0,
		   (struct sockaddr *)&ctrl_dst, sizeof(ctrl_dst)) < 0)
		ALOGW("DMS: failed to register QRTR lookup: %s",
		      strerror(errno));

	for (;;) {
		struct qrtr_ctrl_pkt rx;
		ssize_t n = recv(fd, &rx, sizeof(rx), 0);

		if (n < 0) {
			if (errno == EINTR)
				continue;
			usleep(200000);
			continue;
		}
		if ((size_t)n < sizeof(rx))
			continue;

		if (le32toh(rx.cmd) == QRTR_TYPE_NEW_SERVER &&
		    le32toh(rx.server.node) != 0) {
			uint32_t svc = le32toh(rx.server.service);
			uint32_t node = le32toh(rx.server.node);
			uint32_t port = le32toh(rx.server.port);

			if (svc == QMI_UIM_QRTR_SERVICE)
				sdx55_uim_powerup_slots(node, port);
			else if (svc == QMI_DMS_QRTR_SERVICE)
				sdx55_dms_read_imeis(node, port);
		}
	}

	return NULL;
}

static void start_detached_thread(void *(*fn)(void *))
{
	pthread_t tid;
	pthread_attr_t attr;

	pthread_attr_init(&attr);
	pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
	if (pthread_create(&tid, &attr, fn, NULL) != 0)
		ALOGE("Failed to start helper thread");
	pthread_attr_destroy(&attr);
}

int main(void)
{
	int inot_fd = inotify_init1(IN_CLOEXEC);
	char buf[4096];

	start_detached_thread(sdx55_tftp_thread);
	start_detached_thread(sdx55_uim_thread);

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
