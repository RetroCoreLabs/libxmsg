/*
 * fa_test_store.h - a small COSMOS file store in memory, the program's side of the file server
 * (FaServerStorage) for the tests.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ronny Hansen
 *
 * Test code: static functions, included by one test file each. The including file defines
 * MAX_FILES, MAX_FILE_SIZE and MAX_SEATS first. The store answers in SINTRAN terms: error numbers
 * from fa_replies.h, 64-byte object entries laid out as fa_entry_parse() reads them. Nothing in
 * it is a measured SINTRAN behaviour; it only has to be consistent, so that what the client gets
 * back can be checked against what was put in.
 */
#ifndef FA_TEST_STORE_H
#define FA_TEST_STORE_H

#include "libcosmos/fa/fa_server.h"

#include <stdio.h>
#include <string.h>
typedef struct StoreFile
{
    bool used;
    char name[FA_SERVER_NAME_MAX]; /* "NAME:TYPE" */
    uint8_t data[MAX_FILE_SIZE];
    uint32_t length;
} StoreFile;

typedef struct Store
{
    StoreFile files[MAX_FILES];
    int open_file[MAX_SEATS]; /* index into files, -1 none */
    bool slow;                /* answer every job later (FA_STORAGE_PENDING) */
    FaServerJob *held[MAX_SEATS];
    char last_open_user[FA_SERVER_NAME_MAX]; /* the user the last open was given */
    bool trace;                              /* print every job and its answer (the live test) */
    uint32_t jobs;
    uint32_t jobs_held;
    uint32_t session_ends;
} Store;

static Store s_store;

static int store_find(const char *name)
{
    unsigned i;
    for (i = 0; i < MAX_FILES; i++)
    {
        if (s_store.files[i].used && strcmp(s_store.files[i].name, name) == 0)
        {
            return (int)i;
        }
    }
    return -1;
}

static int store_add(const char *name, const uint8_t *data, uint32_t length)
{
    unsigned i;
    for (i = 0; i < MAX_FILES; i++)
    {
        StoreFile *f = &s_store.files[i];
        if (!f->used)
        {
            f->used = true;
            snprintf(f->name, sizeof f->name, "%s", name);
            if (data != NULL)
            {
                memcpy(f->data, data, length);
            }
            f->length = length;
            return (int)i;
        }
    }
    return -1;
}

static void put_be16(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 8u);
    p[1] = (uint8_t)v;
}

static void put_be32(uint8_t *p, uint32_t v)
{
    put_be16(p, v >> 16u);
    put_be16(p + 2, v & 0xFFFFu);
}

/* A 64-byte object entry as fa_entry_parse reads it: name and type ended by an apostrophe,
 * pages at 52, the length minus one at 56. */
static void store_entry(const StoreFile *f, uint16_t object, uint8_t *out)
{
    const char *colon = strchr(f->name, ':');
    size_t nlen = (colon != NULL) ? (size_t)(colon - f->name) : strlen(f->name);
    size_t tlen = (colon != NULL) ? strlen(colon + 1) : 0u;

    memset(out, 0, FA_OBJECT_ENTRY_SIZE);
    put_be16(out, 0x8000u);
    memcpy(out + 2, f->name, nlen);
    out[2 + nlen] = '\'';
    if (colon != NULL)
    {
        memcpy(out + 18, colon + 1, tlen);
        if (tlen < 4u)
        {
            out[18 + tlen] = '\'';
        }
    }
    put_be16(out + 22, object);
    put_be16(out + 24, object);
    put_be32(out + 52, (f->length + FA_BLOCK_SIZE - 1u) / FA_BLOCK_SIZE);
    put_be32(out + 56, (f->length == 0u) ? 0xFFFFFFFFu : f->length - 1u);
}

static void store_answer(FaServerJob *job)
{
    int *open = &s_store.open_file[job->seat];
    StoreFile *f = (*open >= 0) ? &s_store.files[*open] : NULL;
    unsigned i;

    switch (job->kind)
    {
    case FA_JOB_CHECK_USER:
        if (strcmp(job->user, "SYSTEM") != 0)
        {
            job->error = FA_ERR_WRONG_PASSWORD;
        }
        break;
    case FA_JOB_OPEN:
    {
        int at = store_find(job->name);
        snprintf(s_store.last_open_user, sizeof s_store.last_open_user, "%s", job->user);
        if (job->create)
        {
            if (at >= 0)
            {
                job->error = FA_ERR_FILE_EXISTS;
                break;
            }
            at = store_add(job->name, NULL, 0);
        }
        if (at < 0)
        {
            job->error = FA_ERR_NO_SUCH_FILE;
            break;
        }
        *open = at;
        job->file_number = (uint16_t)(at + 1);
        job->length = s_store.files[at].length;
        break;
    }
    case FA_JOB_FILE_INFO:
        store_entry(f, (uint16_t)*open, job->entry);
        break;
    case FA_JOB_READ:
    {
        uint32_t from = job->value * FA_BLOCK_SIZE;
        memset(job->block, 0, FA_BLOCK_SIZE);
        if (from >= f->length)
        {
            job->error = FA_ERR_PAGE_NOT_IN_FILE;
            break;
        }
        memcpy(job->block, f->data + from,
               (f->length - from < FA_BLOCK_SIZE) ? f->length - from : FA_BLOCK_SIZE);
        break;
    }
    case FA_JOB_WRITE:
    {
        uint32_t from = job->value * FA_BLOCK_SIZE;
        if (from + FA_BLOCK_SIZE > MAX_FILE_SIZE)
        {
            job->error = FA_ERR_PAGE_NOT_IN_FILE;
            break;
        }
        memcpy(f->data + from, job->block, FA_BLOCK_SIZE);
        if (from + FA_BLOCK_SIZE > f->length)
        {
            f->length = from + FA_BLOCK_SIZE; /* until set end of file says otherwise */
        }
        break;
    }
    case FA_JOB_SET_END:
        f->length = job->value;
        break;
    case FA_JOB_CLOSE:
        *open = -1;
        break;
    case FA_JOB_NEXT_ENTRY:
        for (i = job->value; i < MAX_FILES; i++)
        {
            StoreFile *g = &s_store.files[i];
            if (g->used && (job->name[0] == '\0' || strcmp(job->name, g->name) == 0))
            {
                job->user_index = 1;
                job->object_index = (uint16_t)i;
                store_entry(g, (uint16_t)i, job->entry);
                return;
            }
        }
        job->error = FA_ERR_END_OF_DIRECTORY;
        break;
    case FA_JOB_DIRECTORY:
        memset(job->entry, 0, sizeof job->entry);
        memcpy(job->entry + 10, "PACK-ONE'", 9);
        break;
    case FA_JOB_USER:
        snprintf(job->found_name, sizeof job->found_name, "%s", "SYSTEM");
        break;
    case FA_JOB_SESSION_END:
        s_store.session_ends++;
        *open = -1;
        break;
    case FA_JOB_RELEASE:
    case FA_JOB_NONE:
        break;
    }
}

static const char *store_job_name(FaJobKind k)
{
    static const char *const names[] = {
        "none",  "check user", "open",       "file info", "read", "write",      "set end",
        "close", "release",    "next entry", "directory", "user", "session end"};
    return ((unsigned)k < sizeof names / sizeof names[0]) ? names[k] : "?";
}

static void store_trace(const FaServerJob *job)
{
    printf("  job seat %u: %-11s user \"%s\" asker \"%s\" name \"%s\"%s access '%c' value %u"
           "  -> error %u, length %u, file %u, user %u, object %u\n",
           job->seat, store_job_name(job->kind), job->user, job->asker, job->name,
           job->create ? " (create)" : "", (job->access != '\0') ? job->access : ' ',
           (unsigned)job->value, (unsigned)job->error, (unsigned)job->length,
           (unsigned)job->file_number, (unsigned)job->user_index, (unsigned)job->object_index);
}

static int store_run(void *ctx, FaServerJob *job)
{
    (void)ctx;
    s_store.jobs++;
    if (s_store.slow && job->kind != FA_JOB_SESSION_END)
    {
        s_store.held[job->seat] = job;
        s_store.jobs_held++;
        return FA_STORAGE_PENDING;
    }
    store_answer(job);
    if (s_store.trace)
    {
        store_trace(job);
    }
    return FA_STORAGE_DONE;
}

#endif /* FA_TEST_STORE_H */
