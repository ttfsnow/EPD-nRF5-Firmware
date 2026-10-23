#include "EPD_config.h"

#include <string.h>

#include "app_scheduler.h"
#include "fds.h"
#include "nordic_common.h"
#include "nrf_log.h"

#define CONFIG_FILE_ID 0x0000
#define CONFIG_REC_KEY 0x0001

#define LIST_FILE_ID 0x0001
#define LIST_REC_KEY 0x0001

static uint8_t m_list[EPD_LIST_MAX];
static uint16_t m_list_len;

static void fds_evt_handler(fds_evt_t const* const p_fds_evt) {
    NRF_LOG_DEBUG("fds evt: id=%d result=%d\n", p_fds_evt->id, p_fds_evt->result);
}

static void run_fds_gc(void* p_event_data, uint16_t event_size) {
    NRF_LOG_DEBUG("run garbage collection (fds_gc)\n");
    fds_gc();
}

void epd_config_init(epd_config_t* cfg) {
    ret_code_t ret;

    ret = fds_register(fds_evt_handler);
    if (ret != NRF_SUCCESS) {
        NRF_LOG_ERROR("fds_register failed, code=%d\n", ret);
        return;
    }

    ret = fds_init();
    if (ret != NRF_SUCCESS) {
        NRF_LOG_ERROR("fds_init failed, code=%d\n", ret);
        return;
    }

    run_fds_gc(NULL, 0);
}

void epd_config_read(epd_config_t* cfg) {
    fds_flash_record_t flash_record;
    fds_record_desc_t record_desc;
    fds_find_token_t ftok;

    memset(cfg, 0xFF, sizeof(epd_config_t));
    memset(&ftok, 0x00, sizeof(fds_find_token_t));

    if (fds_record_find(CONFIG_FILE_ID, CONFIG_REC_KEY, &record_desc, &ftok) != NRF_SUCCESS) {
        NRF_LOG_DEBUG("epd_config_load: record not found\n");
        return;
    }
    if (fds_record_open(&record_desc, &flash_record) != NRF_SUCCESS) {
        NRF_LOG_ERROR("epd_config_load: record open failed!");
        return;
    }
#ifdef S112
    uint32_t record_len = flash_record.p_header->length_words * sizeof(uint32_t);
#else
    uint32_t record_len = flash_record.p_header->tl.length_words * sizeof(uint32_t);
#endif
    memcpy(cfg, flash_record.p_data, MIN(sizeof(epd_config_t), record_len));
    fds_record_close(&record_desc);
}

void epd_config_write(epd_config_t* cfg) {
    ret_code_t ret;
    fds_record_t record;
    fds_record_desc_t record_desc;
    fds_find_token_t ftok;

    record.file_id = CONFIG_FILE_ID;
    record.key = CONFIG_REC_KEY;
#ifdef S112
    record.data.p_data = (void*)cfg;
    record.data.length_words = BYTES_TO_WORDS(sizeof(epd_config_t));
#else
    fds_record_chunk_t record_chunk;
    record_chunk.p_data = cfg;
    record_chunk.length_words = BYTES_TO_WORDS(sizeof(epd_config_t));
    record.data.p_chunks = &record_chunk;
    record.data.num_chunks = 1;
#endif

    memset(&ftok, 0x00, sizeof(fds_find_token_t));
    ret = fds_record_find(CONFIG_FILE_ID, CONFIG_REC_KEY, &record_desc, &ftok);
    if (ret == NRF_SUCCESS)
        ret = fds_record_update(&record_desc, &record);
    else
        ret = fds_record_write(&record_desc, &record);

    if (ret != NRF_SUCCESS) {
        NRF_LOG_ERROR("epd_config_save: record write/update failed, code=%d\n", ret);
        if (ret == FDS_ERR_NO_SPACE_IN_FLASH) app_sched_event_put(NULL, 0, run_fds_gc);
    }
}

void epd_config_clear(epd_config_t* cfg) {
    ret_code_t ret;
    fds_record_desc_t record_desc;
    fds_find_token_t ftok;

    memset(&ftok, 0x00, sizeof(fds_find_token_t));
    if (fds_record_find(CONFIG_FILE_ID, CONFIG_REC_KEY, &record_desc, &ftok) != NRF_SUCCESS) {
        NRF_LOG_DEBUG("epd_config_clear: record not found\n");
        return;
    }

    ret = fds_record_delete(&record_desc);
    if (ret != NRF_SUCCESS) {
        NRF_LOG_ERROR("fds_record_delete failed, code=%d\n", ret);
    }
}

bool epd_config_empty(epd_config_t* cfg) {
    for (uint8_t i = 0; i < EPD_CONFIG_SIZE; i++) {
        if (((uint8_t*)cfg)[i] != 0xFF) return false;
    }
    return true;
}

/* ---------------- 待办 / 课程表 ---------------- */

uint8_t* epd_list_buf(void) { return m_list; }

uint16_t epd_list_length(void) { return m_list_len; }

void epd_list_set_length(uint16_t len) {
    if (len > EPD_LIST_TEXT_MAX) len = EPD_LIST_TEXT_MAX;
    m_list_len = len;
}

void epd_list_read(void) {
    fds_flash_record_t flash_record;
    fds_record_desc_t record_desc;
    fds_find_token_t ftok;

    memset(m_list, 0, sizeof(m_list));
    m_list_len = 0;

    memset(&ftok, 0x00, sizeof(fds_find_token_t));
    if (fds_record_find(LIST_FILE_ID, LIST_REC_KEY, &record_desc, &ftok) != NRF_SUCCESS) return;
    if (fds_record_open(&record_desc, &flash_record) != NRF_SUCCESS) return;

#ifdef S112
    uint32_t record_len = flash_record.p_header->length_words * sizeof(uint32_t);
#else
    uint32_t record_len = flash_record.p_header->tl.length_words * sizeof(uint32_t);
#endif
    memcpy(m_list, flash_record.p_data, MIN(sizeof(m_list), record_len));
    fds_record_close(&record_desc);

    uint16_t len = (uint16_t)((m_list[EPD_LIST_MAX - 2] << 8) | m_list[EPD_LIST_MAX - 1]);
    m_list_len = MIN(EPD_LIST_TEXT_MAX, len);
}

void epd_list_save(void) {
    ret_code_t ret;
    fds_record_t record;
    fds_record_desc_t record_desc;
    fds_find_token_t ftok;

    m_list[EPD_LIST_MAX - 2] = (m_list_len >> 8) & 0xFF;
    m_list[EPD_LIST_MAX - 1] = m_list_len & 0xFF;

    record.file_id = LIST_FILE_ID;
    record.key = LIST_REC_KEY;
#ifdef S112
    record.data.p_data = (void*)m_list;
    record.data.length_words = BYTES_TO_WORDS(sizeof(m_list));
#else
    fds_record_chunk_t record_chunk;
    record_chunk.p_data = m_list;
    record_chunk.length_words = BYTES_TO_WORDS(sizeof(m_list));
    record.data.p_chunks = &record_chunk;
    record.data.num_chunks = 1;
#endif

    memset(&ftok, 0x00, sizeof(fds_find_token_t));
    ret = fds_record_find(LIST_FILE_ID, LIST_REC_KEY, &record_desc, &ftok);
    if (ret == NRF_SUCCESS)
        ret = fds_record_update(&record_desc, &record);
    else
        ret = fds_record_write(&record_desc, &record);

    if (ret != NRF_SUCCESS) {
        NRF_LOG_ERROR("epd_list_save failed, code=%d\n", ret);
        if (ret == FDS_ERR_NO_SPACE_IN_FLASH) app_sched_event_put(NULL, 0, run_fds_gc);
    }
}

void epd_list_clear(void) {
    fds_record_desc_t record_desc;
    fds_find_token_t ftok;

    m_list_len = 0;
    memset(m_list, 0, sizeof(m_list));

    memset(&ftok, 0x00, sizeof(fds_find_token_t));
    if (fds_record_find(LIST_FILE_ID, LIST_REC_KEY, &record_desc, &ftok) == NRF_SUCCESS) {
        fds_record_delete(&record_desc);
    }
}
