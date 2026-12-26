// Private to the serialized developer file worker. HTTP service buffers the
// next network data while this worker writes to SD, independently of SOC.
#pragma once

static BB_MENU_CODE bool pull_peer(int fd, const char *url)
{
    struct sockaddr_in peer;
    socklen_t len = sizeof peer;
    if (getpeername(fd, (struct sockaddr *)&peer, &len) || peer.sin_family != AF_INET) return false;
    const u8 *ip = (const u8 *)&peer.sin_addr;
    char prefix[40];
    snprintf(prefix, sizeof prefix, "http://%u.%u.%u.%u:", ip[0], ip[1], ip[2], ip[3]);
    if (strncmp(url, prefix, strlen(prefix))) return false;
    const char *port = url + strlen(prefix);
    size_t digits = strspn(port, "0123456789");
    return digits && digits <= 5 && atoi(port) > 0 && atoi(port) <= 65535 &&
           port[digits] == '/' && !strpbrk(port, "@\\\r\n\t#");
}

static BB_MENU_CODE bool pull_body(FILE *out, const char *url, u32 offset, u32 total, u8 *buf)
{
    httpcContext ctx;
    if (R_FAILED(httpcInit(0x10000))) return false;
    bool opened = R_SUCCEEDED(httpcOpenContext(&ctx, HTTPC_METHOD_GET, url, 0));
    if (!opened) goto done;
    char header[48], expected[48];
    if (offset) {
        snprintf(header, sizeof header, "bytes=%lu-", (unsigned long)offset);
        if (R_FAILED(httpcAddRequestHeaderField(&ctx, "Range", header))) goto done;
    }
    u32 status;
    if (R_FAILED(httpcBeginRequest(&ctx)) ||
        R_FAILED(httpcGetResponseStatusCodeTimeout(&ctx, &status, 15000000000ULL)) ||
        status != (offset ? 206u : 200u)) goto done;
    snprintf(expected, sizeof expected, "%lu", (unsigned long)(total - offset));
    if (R_FAILED(httpcGetResponseHeader(&ctx, "Content-Length", header, sizeof header)) ||
        strcmp(header, expected)) goto done;
    if (offset) {
        snprintf(expected, sizeof expected, "bytes %lu-%lu/%lu", (unsigned long)offset,
                 (unsigned long)total - 1, (unsigned long)total);
        if (R_FAILED(httpcGetResponseHeader(&ctx, "Content-Range", header, sizeof header)) ||
            strcmp(header, expected)) goto done;
    }
    u32 received = 0;
    while (offset < total && !files_busy && !devnet_stopping()) {
        u32 n = total - offset, after;
        if (n > 65536) n = 65536;
        Result rc = httpcReceiveDataTimeout(&ctx, buf, n, 15000000000ULL);
        if ((R_FAILED(rc) && rc != HTTPC_RESULTCODE_DOWNLOADPENDING) ||
            R_FAILED(httpcGetDownloadSizeState(&ctx, &after, NULL)) || after - received != n ||
            fwrite(buf, 1, n, out) != n) break;
        received = after;
        offset += n;
    }
done:
    if (opened) {
        if (offset != total) httpcCancelConnection(&ctx);
        httpcCloseContext(&ctx);
    }
    httpcExit();
    return offset == total;
}

// Read back the closed file, including any prefix left by an earlier attempt.
static BB_MENU_CODE bool pull_verify(const char *part, u32 total, const char *expected, u8 *buf)
{
    FILE *in = fopen(part, "rb");
    if (!in) return false;
    mbedtls_sha256_context hash;
    mbedtls_sha256_init(&hash);
    bool ok = !mbedtls_sha256_starts_ret(&hash, 0);
    while (ok && total && !files_busy && !devnet_stopping()) {
        u32 n = total > 65536 ? 65536 : total;
        ok = fread(buf, 1, n, in) == n && !mbedtls_sha256_update_ret(&hash, buf, n);
        total -= n;
    }
    u8 digest[32];
    ok = ok && !total && fgetc(in) == EOF && !ferror(in) && !mbedtls_sha256_finish_ret(&hash, digest);
    mbedtls_sha256_free(&hash);
    fclose(in);
    if (!ok) return false;
    char hex[65];
    for (int i = 0; i < 32; ++i) sprintf(hex + 2*i, "%02x", digest[i]);
    return !strcasecmp(expected, hex);
}

static BB_MENU_CODE void pull_game(int fd, const char *args)
{
    char line[PATH_LEN + 320], path[PATH_LEN], part[PATH_LEN + 80];
    if (strlen(args) >= sizeof line) goto invalid;
    strcpy(line, args);
    bool force = strip_force(line);
    size_t len = strlen(line);
    bool overwrite = len > 10 && !strcmp(line + len - 10, " overwrite");
    if (overwrite) line[len - 10] = 0;
    char *raw = strchr(line, ' '), *hash = strrchr(line, ' ');
    if (!raw || raw == hash) goto invalid;
    *raw++ = 0;
    *hash++ = 0;
    char *size = strrchr(raw, ' ');
    if (!size || strlen(hash) != 64 || strspn(hash, "0123456789abcdefABCDEF") != 64) goto invalid;
    *size++ = 0;
    if (!*size || strlen(size) > 10 || strspn(size, "0123456789") != strlen(size)) goto invalid;
    unsigned long long total = strtoull(size, NULL, 10);
    if (!total || total > 0xffffffffULL || !pull_peer(fd, line) ||
        !sd_path(raw, path, sizeof path - 80) || !sd_write_allowed(path, force)) goto invalid;
    struct stat st;
    bool existed = !stat(path, &st);
    if ((existed && (!overwrite || !S_ISREG(st.st_mode))) || (!existed && errno != ENOENT) ||
        !make_parents(path, false)) goto invalid;
    snprintf(part, sizeof part, "%s.%s.part", path, hash);
    bool resume = total > 50 * 1024 * 1024;
    u32 offset = 0;
    if (resume && !stat(part, &st) && st.st_size > 0 && (unsigned long long)st.st_size <= total)
        offset = st.st_size;
    u8 *buf = malloc(65536);
    FILE *out = buf ? fopen(part, offset ? "ab" : "wb") : NULL;
    bool ok = out && (offset == total || pull_body(out, line, offset, total, buf));
    if (out && fclose(out)) ok = false;
    if (ok && !files_busy && !devnet_stopping()) {
        ok = pull_verify(part, total, hash, buf);
        if (!ok && !files_busy && !devnet_stopping()) remove(part);
    }
    free(buf);
    if (ok && !files_busy && !devnet_stopping()) {
        publish_upload(fd, path, part, total, existed, hash);
        return;
    }
    if (!resume && out) remove(part);
    send_json(fd, "{\"error\":\"pull interrupted or SD size/hash verification failed\"}");
    return;
invalid:
    send_json(fd, "{\"error\":\"invalid pull, existing target or inaccessible destination\"}");
}
