/*
 * fa_server.h - a COSMOS file-access SERVER (what SINTRAN calls *FA-SERVER), without a carrier.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ronny Hansen
 *
 * The design: extras/docs/cosmos/file-server-design.md. In short:
 *
 *  - The server does not know how messages travel. The carrier (a libxmsg node, or ndmonlib's
 *    own XMSG ports) hands it the connect letter and every later message body, and sends what
 *    the server gives it through `deliver`. A message is the XMSG body: the bytes after the 28-byte
 *    SINTRAN and XMSG headers, a fragmented data message joined into one.
 *  - The server opens no files and decides no access rights. The program supplies the storage
 *    operations (FaServerStorage) in SINTRAN terms and gets each request as a job. A job may be
 *    answered inside the call (a PC) or later with fa_server_job_done() (a slow card on a
 *    board). At most one job per conversation is outstanding.
 *  - Nothing is allocated. The program gives the seats (one per conversation) and the server's
 *    own state; a seat holds one 2048-byte block, the largest item.
 *
 * The exchange, measured on every request of the five captures in extras/tests/vectors/fa_*.h:
 * each client message is answered by a short ack (07A2 <client word> <ack count> 00 922A), and
 * a request then by its reply as a separate message (07F0 <client word> <counter> 00 <token>
 * 92 <op> 92 <seq> <fields> F2 00FF), and a read by the block's two data messages after the
 * reply. Everything is sent at once; the link below paces it (a real server's ack, reply and
 * first data message leave as one burst of four frames, xmsg-decode skill).
 */
#ifndef FA_SERVER_H
#define FA_SERVER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "libcosmos/fa/fa_envelope.h"
#include "libcosmos/fa/fa_replies.h"
#include "libcosmos/fa/fa_requests.h"

#ifdef __cplusplus
extern "C"
{
#endif

/** Default limits, from the COSMOS operator guide via the sintranx session (not checked). */
#define FA_SERVER_DEFAULT_SEATS 29u

/** Token on the server's short acks. MEASURED 922A in all five captures, two servers (D102 in
 *  read, write, listing and refused open; D100 in statistics). */
#define FA_TOKEN_SERVER_ACK 0x922Au

/** Token on the second data message of a block the server sends. MEASURED on every block of
 *  the read capture. */
#define FA_TOKEN_SERVER_DATA_SECOND 0x0001u

/** Largest reply the server builds (a walk entry is 98 bytes). */
#define FA_SERVER_REPLY_MAX 128u

/** Most bytes of a name the server passes to storage (a SINTRAN file spec, a user). */
#define FA_SERVER_NAME_MAX 64u

/** What a job asks the storage to do. */
typedef enum FaJobKind
{
    FA_JOB_NONE = 0,
    FA_JOB_CHECK_USER, /**< reserve: may `user` with `password` use this server */
    FA_JOB_OPEN,       /**< open `name` */
    FA_JOB_FILE_INFO,  /**< the open file's 64-byte object entry */
    FA_JOB_READ,       /**< read block `value` of the open file into `block` */
    FA_JOB_WRITE,      /**< write `block` as block `value` of the open file */
    FA_JOB_SET_END,    /**< set the open file's length to `value` bytes */
    FA_JOB_CLOSE,      /**< close the open file */
    FA_JOB_RELEASE,    /**< the client releases its reservation */
    FA_JOB_NEXT_ENTRY, /**< the next file of `user` matching `name`, from object `value` */
    FA_JOB_DIRECTORY,  /**< the 42-byte directory entry number `value` */
    FA_JOB_USER,       /**< the name of user number `value` */
    FA_JOB_SESSION_END /**< the conversation ended; close what it had open */
} FaJobKind;

/** Return values of a storage operation. */
#define FA_STORAGE_DONE    0 /**< the job's results are filled in */
#define FA_STORAGE_PENDING 1 /**< fa_server_job_done() will be called later */

/**
 * One request to the storage, with its results. The server fills the inputs; the storage fills
 * `error` (0, or a SINTRAN error number that goes to the client unchanged) and the results its
 * kind names.
 */
typedef struct FaServerJob
{
    FaJobKind kind;
    unsigned seat; /**< which conversation (index into the seats) */

    /* Inputs. */
    char user[FA_SERVER_NAME_MAX];  /**< CHECK_USER: the user whose directory is asked for;
                                         NEXT_ENTRY: the user named in the walk, as typed;
                                         OPEN: the user in "(USER)NAME:TYPE", "" when the name
                                         came without one */
    char asker[FA_SERVER_NAME_MAX]; /**< CHECK_USER: "<process>  <user>" on the client, as sent */
    uint16_t password; /**< CHECK_USER: the folded password word (sintran_password_fold) */
    char name[FA_SERVER_NAME_MAX]; /**< OPEN: the file without quotes; NEXT_ENTRY: the name typed */
    bool create;                   /**< OPEN: the name came in quotes (create the file) */
    char access;                   /**< OPEN: the character after the apostrophe: 'W' write;
                                         '.', 'T', 'U' seen on reads (BUGS.md C1); 'V'
                                         from D100's COPY-FILE (live, 9 December 2026) */
    uint16_t open_option;          /**< OPEN: field 3 when sent (0001 on a write), else 0 */
    uint32_t value;                /**< block number, block size, length, index, as named above */
    uint8_t *block;                /**< READ: fill FA_BLOCK_SIZE bytes (pad the end with zeros);
                                         WRITE: the FA_BLOCK_SIZE bytes received */

    /* Results. */
    uint16_t error;        /**< 0 or a SINTRAN error number */
    uint16_t file_number;  /**< OPEN */
    uint32_t length;       /**< OPEN: the file's length in bytes */
    uint8_t entry[64];     /**< FILE_INFO, NEXT_ENTRY: the object entry (FA_OBJECT_ENTRY_SIZE);
                                     DIRECTORY: the first 42 bytes */
    uint16_t user_index;   /**< NEXT_ENTRY: in, the user number the client sent (0 on the
                                     first request); out, the entry owner's user number */
    uint16_t object_index; /**< NEXT_ENTRY: the entry's object number */
    char found_name[17];   /**< USER: the user's name, at most 16 characters */
} FaServerJob;

/** The program's storage. Every operation gets the job and returns FA_STORAGE_DONE or
 *  FA_STORAGE_PENDING. */
typedef struct FaServerStorage
{
    void *ctx;
    int (*run)(void *ctx, FaServerJob *job);
} FaServerStorage;

/** One conversation. The program provides an array of these; the server owns their contents. */
typedef struct FaServerSeat
{
    bool used;
    uint32_t carrier_ref;  /**< the carrier's own reference, from the letter */
    uint16_t client_word;  /**< the word in the client's letter, stamped on all we send */
    uint16_t conversation; /**< our number for this conversation (offset 4 of the confirm) */
    FaCounter counter;     /**< replies and data messages */
    uint8_t ack_count;     /**< short acks sent */
    bool reserved;         /**< a reserve was accepted */
    bool file_open;        /**< a file is open (the requests do not name it: one at a time) */

    /* The request being answered. */
    uint16_t op;
    uint16_t seq;
    uint8_t req_counter;  /**< the request's counter byte, to tell a repeat */
    bool busy;            /**< a job is out */
    uint8_t write_halves; /**< data messages of a write block received so far (0..2) */

    /* The last answer, sent again when the request is repeated. */
    bool answered;
    uint8_t last_ack[FA_ENVELOPE_SIZE];
    uint8_t last_reply[FA_SERVER_REPLY_MAX];
    size_t last_reply_len;
    uint8_t last_data_counter[2]; /**< counter bytes of the two data messages, 0 when none */

    /* The data messages of the block being written: which have been taken, their counter bytes
     * and the ack sent for each, so a data message sent again (the ack was not seen) gets the
     * same ack and is not taken as the block's other half. Cleared by every new request. */
    uint8_t data_taken;      /**< bit 0: first half taken, bit 1: second half taken */
    uint8_t data_counter[2]; /**< the counter byte of each half taken */
    uint8_t data_ack[2][FA_ENVELOPE_SIZE];

    FaServerJob job;
    uint8_t block[FA_BLOCK_SIZE];
} FaServerSeat;

/** Counts, for tests and for a program's status page. */
typedef struct FaServerStats
{
    uint32_t letters;       /**< connect letters accepted */
    uint32_t letters_again; /**< a letter repeated for a conversation that exists */
    uint32_t refused_full;  /**< letters dropped: every seat taken */
    uint32_t requests;      /**< requests answered */
    uint32_t repeats;       /**< requests or data messages repeated, handled without a new job */
    uint32_t unknown_conversation; /**< messages for no conversation we have */
    uint32_t unsupported;          /**< requests acknowledged but not answered (not implemented) */
    uint32_t malformed;            /**< messages that could not be read */
} FaServerStats;

/**
 * Send one message body to the client of a conversation.
 * @param ctx         FaServerConfig.deliver_ctx.
 * @param carrier_ref The reference the carrier gave with the letter.
 * @param seat        The conversation.
 * @param body        The body.
 * @param len         Its length (even).
 */
typedef void (*FaServerDeliverFn)(void *ctx, uint32_t carrier_ref, unsigned seat,
                                  const uint8_t *body, size_t len);

/** Set-up. */
typedef struct FaServerConfig
{
    FaServerSeat *seats; /**< the program's array */
    unsigned seat_count; /**< its length */
    FaServerStorage storage;
    FaServerDeliverFn deliver;
    void *deliver_ctx;
    /** Our first conversation number; it counts up by one per conversation. Real servers'
     *  numbers are small (0004, 003F, 0042 to 0046 in the captures) and a live D100 ignored a
     *  confirm carrying 0E02 (xmsg-decode skill). What a real server does when the number
     *  grows large is not known (BUGS.md S1). */
    uint16_t first_conversation;
    /** Token on our replies and first data messages. MEASURED 90BB (D102, four captures) and
     *  9081 (D100); how a real server picks it is NOT known, so the program chooses. */
    uint16_t token;
} FaServerConfig;

/** The server's state. */
typedef struct FaServer
{
    FaServerConfig cfg;
    uint16_t next_conversation;
    FaServerStats stats;
    uint8_t out[FA_DATA_MESSAGE_SIZE]; /**< where each message is built before `deliver` */
} FaServer;

/**
 * @brief Start a server: clears every seat.
 * @return true when the config is usable (seats, a count, storage.run and deliver).
 */
bool fa_server_init(FaServer *s, const FaServerConfig *cfg);

/**
 * @brief A connect letter for *FA-SERVER arrived.
 *
 * The XROUT form the client sent (fa_build_connect_letter): 1B 41 <len> FF 0A "*FA-SERVER"
 * FE <n> <system> | 07E2 0000 <word> 6400 A200 FF00. The server takes a seat and answers
 * 07D2 <word> <conversation> 6400. A letter repeated with the same carrier_ref and word, while
 * its conversation exists, gets the same confirm again and no new seat.
 * @param carrier_ref The carrier's reference for where the answers go; the server passes it to
 *                    `deliver` unchanged.
 * @return The seat, or -1 when the letter is malformed or every seat is taken.
 */
int fa_server_letter(FaServer *s, uint32_t carrier_ref, const uint8_t *body, size_t len);

/**
 * @brief Any later message from a client: a request, a short ack, a data message or
 *        session finished. The conversation is found from the number at offset 2.
 */
void fa_server_message(FaServer *s, const uint8_t *body, size_t len);

/**
 * @brief The storage finished a job it answered FA_STORAGE_PENDING to.
 * @param job The seat's job, results filled in.
 */
void fa_server_job_done(FaServer *s, FaServerJob *job);

/** @brief Seats in use. */
unsigned fa_server_seats_used(const FaServer *s);

/**
 * @brief Is this message body a connect letter for *FA-SERVER? Reads only; counts nothing.
 */
bool fa_server_is_letter(const uint8_t *body, size_t len);

/**
 * @brief Give a seat back at once, sending nothing and telling the storage nothing.
 *
 * For a carrier that took a letter and then could not carry the conversation (no room for its
 * session); nothing can be open in the seat then. A conversation that ends normally ends with
 * session finished instead.
 */
void fa_server_forget(FaServer *s, unsigned seat);

#ifdef __cplusplus
}
#endif

#endif /* FA_SERVER_H */
