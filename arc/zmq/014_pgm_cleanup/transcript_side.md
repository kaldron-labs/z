# Codex conversation

## User

why does `ZmqPGM` still have `memAlloc`, `mallocN`, etc.???

## Assistant

I’ll check which allocation wrappers still have callers and what they do beyond allocating memory.

## Activity

    $ cat zmq_pgm/src/ZmqPGMMem{.cc,.hh}; rg -n '\b(memAlloc|mallocN|memAllocZero|malloc0N|memdup|memResize|memFree|ZmqPGM_NEW0?|dupString)\b' zmq_pgm/src -g '!ZmqPGMMem.*' | head -55; rg -in 'allocat|heap|malloc' arc/zmq/00{3,4}*/index.md | head -25
    /* vim:ts=8:sts=8:sw=4:noai:noexpandtab
     *
     * Portable fail fast memory allocation.
     *
     * Run with PGM_DEBUG=gc-friendly to appease most memory profilers.
     *
     * Copyright (c) 2010-2011 Miru Limited.
     *
     * This library is free software; you can redistribute it and/or
     * modify it under the terms of the GNU Lesser General Public
     * License as published by the Free Software Foundation; either
     * version 2.1 of the License, or (at your option) any later version.
     *
     * This library is distributed in the hope that it will be useful,
     * but WITHOUT ANY WARRANTY; without even the implied warranty of
     * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
     * Lesser General Public License for more details.
     *
     * You should have received a copy of the GNU Lesser General Public
     * License along with this library; if not, write to the Free Software
     * Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
     */
    
    #include <ctype.h>
    #include <stdio.h>
    #include <string.h>
    #include <zof/ZuICmp.hh>
    
    #include "ZmqPGMFramework_.hh"
    #include "ZmqPGMMem_.hh"
    
    namespace Zmq::PGMImpl {
    
    //#define MEM_DEBUG
    
    
    /* globals */
    
    bool memGcFriendly  = false;
    
    
    /* locals */
    
    struct DebugKey {
        const char    *key;
        unsigned    value;
    };
    struct DebugKey;
    
    static ZmAtomic<uint32_t> mem_ref_count = 0;
    
    
    static
    bool
    debug_key_matches (
        const char* __restrict__ key,
        const char* __restrict__ token,
        unsigned         length
        )
    {
        for (; length; length--, key++, token++)
        {
            const char k = (*key   == '_') ? '-' : tolower (*key  );
            const char t = (*token == '_') ? '-' : tolower (*token);
            if (k != t)
                return false;
        }
        return *key == '\0';
    }
    
    static
    unsigned
    parseDebugString (
        const char*           __restrict__    string,
        const DebugKey* __restrict__    keys,
        const unsigned            nkeys
        )
    {
        unsigned result = 0;
    
        if (NULL == string)
            return result;
    
        if (ZuICmp<ZuCSpan>::equals(ZuCSpan{string, strlen(string)}, "all"))
        {
            for (unsigned i = 0; i < nkeys; i++)
                result |= keys[i].value;
        }
        else if (ZuICmp<ZuCSpan>::equals(ZuCSpan{string, strlen(string)}, "help"))
        {
            fprintf (stderr, "Supported debug values:");
            for (unsigned i = 0; i < nkeys; i++)
                fprintf (stderr, " %s", keys[i].key);
            fprintf (stderr, "\n");
        }
        else
        {
            while (*string) {
                const char* q = strpbrk (string, ":;, \t");
                if (!q)
                    q = string + strlen (string);
                for (unsigned i = 0; i < nkeys; i++)
                    if (debug_key_matches (keys[i].key, string,
                      (unsigned)(q - string)))
                        result |= keys[i].value;
                string = q;
                if (*string)
                    string++;
            }
        }
        return result;
    }
    
    void
    memInit (void)
    {
        static const DebugKey keys[] = {
            { "gc-friendly", 1 },
        };
        char* env;
        size_t envlen;
        unsigned flags = 0;
    
        if (mem_ref_count.xchAdd(1) > 0)
            return;
    
        const errno_t err = dupenvS (&env, &envlen, "PGM_DEBUG");
        if (0 == err && envlen > 0) {
            flags = parseDebugString (env, keys, std::size (keys));
            memFree (env);
        }
    
        if (flags & 1)
            memGcFriendly = true;
    }
    
    void
    memShutdown (void)
    {
        if (!(uint32_t(mem_ref_count) > 0)) return;
    
        if (mem_ref_count.xchSub(1) != 1)
            return;
    
        /* nop */
    }
    
    /* malloc wrappers to hard fail */
    void*
    memAlloc (
        const size_t    n_bytes
        )
    {
        if (ZuLikely (n_bytes))
        {
            void* mem = malloc (n_bytes);
            if (mem)
                return mem;
    
    #ifdef __GNUC__
            ZmqPGM_FATAL ("file %s: line %d (%s): failed to allocate %zu bytes",
                __FILE__, __LINE__, __func__,
                n_bytes);
    #else
            ZmqPGM_FATAL ("file %s: line %d: failed to allocate %zu bytes",
                __FILE__, __LINE__,
                n_bytes);
    #endif
            abort ();
        }
        return NULL;
    }
    
    void*
    mallocN (
        const size_t    n_blocks,
        const size_t    block_bytes
        )
    {
        size_t bytes;
        if (ZuUnlikely(ZuIntrin::mul(n_blocks, block_bytes, &bytes))) {
    #ifdef __GNUC__
            ZmqPGM_FATAL ("file %s: line %d (%s): overflow allocating %zu*%zu bytes",
                __FILE__, __LINE__, __func__,
                n_blocks, block_bytes);
    #else
            ZmqPGM_FATAL ("file %s: line %d: overflow allocating %zu*%zu bytes",
                __FILE__, __LINE__,
                n_blocks, block_bytes);
    #endif
            abort();
        }
        return memAlloc(bytes);
    }
    
    void*
    memAllocZero (
        const size_t    n_bytes
        )
    {
        if (ZuLikely (n_bytes))
        {
            void* mem = calloc (1, n_bytes);
            if (mem)
                return mem;
    
    #ifdef __GNUC__
            ZmqPGM_FATAL ("file %s: line %d (%s): failed to allocate %zu bytes",
                __FILE__, __LINE__, __func__,
                n_bytes);
    #else
            ZmqPGM_FATAL ("file %s: line %d: failed to allocate %zu bytes",
                __FILE__, __LINE__,
                n_bytes);
    #endif
            abort ();
        }
        return NULL;
    }
    
    void*
    malloc0N (
        const size_t    n_blocks,
        const size_t    block_bytes
        )
    {
        if (ZuLikely (n_blocks && block_bytes))
        {
            void* mem = calloc (n_blocks, block_bytes);
            if (mem)
                return mem;
    
    #ifdef __GNUC__
            ZmqPGM_FATAL ("file %s: line %d (%s): failed to allocate %zu*%zu bytes",
                __FILE__, __LINE__, __func__,
                n_blocks, block_bytes);
    #else
            ZmqPGM_FATAL ("file %s: line %d: failed to allocate %zu*%zu bytes",
                __FILE__, __LINE__,
                n_blocks, block_bytes);
    #endif
            abort ();
        }
        return NULL;
    }
    
    void*
    memdup (
        const void*    mem,
        const size_t    n_bytes
        )
    {
        void* new_mem;
    
        if (ZuLikely (NULL != mem))
        {
            new_mem = memAlloc (n_bytes);
            memcpy (new_mem, mem, n_bytes);
        }
        else
            new_mem = NULL;
    
        return new_mem;
    }
    
    void*
    memResize (
        void*        mem,
        const size_t    n_bytes
        )
    {
        return realloc (mem, n_bytes);
    }
    
    void
    memFree (
        void*        mem
        )
    {
        if (ZuLikely (NULL != mem))
            free (mem);
    }
    
    /* eof */
    
    } // namespace Zmq::PGMImpl
    /* vim:ts=8:sts=8:sw=4:noai:noexpandtab
     *
     * portable fail fast memory allocation.
     *
     * Copyright (c) 2010 Miru Limited.
     *
     * This library is free software; you can redistribute it and/or
     * modify it under the terms of the GNU Lesser General Public
     * License as published by the Free Software Foundation; either
     * version 2.1 of the License, or (at your option) any later version.
     *
     * This library is distributed in the hope that it will be useful,
     * but WITHOUT ANY WARRANTY; without even the implied warranty of
     * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
     * Lesser General Public License for more details.
     *
     * You should have received a copy of the GNU Lesser General Public
     * License along with this library; if not, write to the Free Software
     * Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
     */
    
    #ifndef ZmqPGMMem_HH
    #define ZmqPGMMem_HH
    
    #ifdef HAVE_ALLOCA_H
    #    include <alloca.h>
    #elif defined(_WIN32)
    #    include <malloc.h>
    #else
    #    include <stdlib.h>
    #endif
    #include <string.h>
    
    #include "ZmqPGMTypes.hh"
    
    namespace Zmq::PGMImpl {
    
    extern bool memGcFriendly;
    
    void* memAlloc (const size_t) __attribute__((malloc)) __attribute__((alloc_size(1)));
    void* mallocN (const size_t, const size_t) __attribute__((malloc)) __attribute__((alloc_size(1,
      2)));
    void* memAllocZero (const size_t) __attribute__((malloc)) __attribute__((alloc_size(1)));
    void* malloc0N (const size_t, const size_t) __attribute__((malloc)) __attribute__((alloc_size(1,
      2)));
    void* memdup (const void*, const size_t) __attribute__((malloc));
    void* memResize (void*, const size_t) ;
    void memFree (void*);
    
    /* Convenience memory allocators that wont work well above 32-bit sizes
     */
    #define ZmqPGM_NEW(struct_type, n_structs) \
        ((struct_type*)mallocN ((size_t)sizeof(struct_type), (size_t)(n_structs)))
    #define ZmqPGM_NEW0(struct_type, n_structs) \
        ((struct_type*)malloc0N ((size_t)sizeof(struct_type), (size_t)(n_structs)))
    
    
    inline char* dupString(const char* text)
    {
        if (!text) return nullptr;
        const size_t bytes = strlen(text) + 1;
        return static_cast<char*>(memcpy(memAlloc(bytes), text, bytes));
    }
    
    } // namespace Zmq::PGMImpl
    
    #endif /* ZmqPGMMem_HH */
    zmq_pgm/src/ZmqPGMGetNetByName.cc:67:            netdb = dupString (PATH_NETWORKS);
    zmq_pgm/src/ZmqPGMGetNetByName.cc:82:            netdb = dupString (expanded);
    zmq_pgm/src/ZmqPGMReedSolomon.cc:418:    GF8* V = ZmqPGM_NEW0 (GF8, n * k);
    zmq_pgm/src/ZmqPGMReedSolomon.cc:457:    memFree (V);
    zmq_pgm/src/ZmqPGMNameToIndex.cc:48:    return memAlloc (n_bytes);
    zmq_pgm/src/ZmqPGMNameToIndex.cc:61:    memFree (mem);
    zmq_pgm/src/ZmqPGMGetIfAddrs.cc:424:    struct IfAddrsStorage* ifa = ZmqPGM_NEW0 (struct IfAddrsStorage, if_count);
    zmq_pgm/src/ZmqPGMGetIfAddrs.cc:533:    return memAlloc (n_bytes);
    zmq_pgm/src/ZmqPGMGetIfAddrs.cc:546:    memFree (mem);
    zmq_pgm/src/ZmqPGMGetIfAddrs.cc:638:    struct IfAddrsStorage* ifa = ZmqPGM_NEW0 (struct IfAddrsStorage, n);
    zmq_pgm/src/ZmqPGMGetIfAddrs.cc:786:    struct IfAddrsStorage* ifa = ZmqPGM_NEW0 (struct IfAddrsStorage, n);
    zmq_pgm/src/ZmqPGMGetIfAddrs.cc:1064:    struct IfAddrsStorage* ifa = ZmqPGM_NEW0 (struct IfAddrsStorage, n);
    zmq_pgm/src/ZmqPGMGetIfAddrs.cc:1140:    memFree (ifa);
    zmq_pgm/src/ZmqPGMSecurity_.hh:169:    *buffer = dupString (val);
    zmq_pgm/src/ZmqPGMSecurity_.hh:182:    *buffer = dupString (pValue);
    zmq_pgm/src/ZmqPGMGetNodeAddr.cc:106:        na = static_cast<struct addrinfo*>(memAllocZero (na_len));
    zmq_pgm/src/ZmqPGMGetNodeAddr.cc:252:    na = static_cast<struct addrinfo*>(memAllocZero (na_len));
    zmq_pgm/src/ZmqPGMGetNodeAddr.cc:267:    memFree (res);
    arc/zmq/004_zmq_pgm/index.md:9:point for measuring copies, allocation and interoperability.
    arc/zmq/004_zmq_pgm/index.md:79:and window allocations are unmeasured by Z. Hub allocations use its
    arc/zmq/004_zmq_pgm/index.md:80:registered application allocator and named queue and message heaps.
    arc/zmq/004_zmq_pgm/index.md:109:startup and allocator registration. The fixture saw the same three
    arc/zmq/004_zmq_pgm/index.md:183:declarations. The port still allocates the same transport storage and
    arc/zmq/004_zmq_pgm/index.md:184:performs the stage 1 copies and socket calls. Those private allocations
    arc/zmq/004_zmq_pgm/index.md:267:The [packet declarations](../../../zmq_pgm/src/ZmqPGMPacket.hh) use `ZuBigEndian` for network-order scalar fields. The checksum field stores the wire bytes returned by the existing checksum routine. A bounded option walk validates the extent of each data, SPM and NAK-list option before accessing it. `ZuIntrin` supplies population count, transmission group shifts and checked allocation arithmetic. The power-of-two constraint is checked before shifting. `ZuCmp` and `ZuHash` compare and index the full TSI. The cached peer lookup also verifies the full identifier. `ZuTokenizer` splits configuration entities and `Zu_nscan` reads the prefix and legacy log mask. Session text uses bounded `ZuArray` storage and typed formatting. Internal checks use `ZmAssert`, and validation paths keep explicit error returns. The active CRT formatting calls at the diagnostic boundary remain for the later Ze conversion.
    arc/zmq/004_zmq_pgm/index.md:285:The Zi, Hub and PGM unit suites and all three wire fixtures passed with no TAP skips. The data packet comparisons retained 210 UDP, 210 native and 208 shared-port originals and the marked repairs. Checksums validated on 314 UDP, 317 native and 304 shared-port packets. Remaining imported findings cover layout, names, numeric constants and array heap IDs. The full patch passed the whitespace check.
    arc/zmq/004_zmq_pgm/index.md:291:Receive repair and Tx retransmit queues use shadow `ZmList` links in the window-owned packet records. Queue frontiers and retry state order are preserved. Setup group and interface lists use typed Zm nodes. Named heaps cover peers, sockets, window storage, packets and setup nodes. The port uses framework reference counts, atomics, locks, scratch storage, monotonic time and owner-local randomness. The rate policy still uses the synchronous sends inherited by this stage. Provider acceptance and timer-driven retry move together in stage 8.
    arc/zmq/004_zmq_pgm/index.md:293:The stage 6 patch hashes to `72e5e6e8a7de2513f7fb35672b6305dd13a6351b`. The first window heap migration left the old release call in an inline wrapper. The unit lifecycle test caught the mismatched free. Window allocation and destruction now use the matching variable-size heap.
    arc/zmq/004_zmq_pgm/index.md:310:The unit suites and all three wire fixtures passed without TAP skips. The scratch test forced heap fallback and verified its retirement. The three fixture runs verified zero live allocations in the named peer, packet, socket and window heaps after close using allocation and free totals. Reusable heap capacity is independent of that count. The comparison matched 210 UDP, 210 native and 208 shared-port originals and the marked repairs, with 322, 315 and 303 validated checksums respectively. Valgrind exited successfully for the unit driver, including descriptor and readiness startup failures. The audit and final patch checks ran on the stage; remaining findings are in the imported code and inherited Zi headers.
    arc/zmq/004_zmq_pgm/index.md:314:Named Zt enums preserve the packet and socket-option values used by the transport. Zt arrays own the setup groups, heartbeat schedule, FEC matrix and diagnostic histogram storage. The Tx and Rx windows retain PGM's eviction and repair policies and allocate slot arrays from named heaps. A slot is indexed by its distance from the window trail, so arbitrary window sizes retain their slot mapping as the 32-bit sequence crosses zero. Compile-time checks cover the wrap and gaps. The live fixture checks release of the named slot allocations and exercises a 17-packet window.
    arc/zmq/004_zmq_pgm/index.md:322:  bounded status value without allocating a diagnostic on normal input.
    arc/zmq/004_zmq_pgm/index.md:327:- **Zi**. The backend registers receive and transmit allocators on the selected
    arc/zmq/003_initial_pgm/index.md:37:errors or lost allocations in the fixture and peer. The existing Clang
    ✓ • 0ms

## Activity

    $ sed -n '402,432p' zmq_pgm/src/ZmqPGMReedSolomon.cc; rg -n 'memGcFriendly|memResize|memdup|\bmallocN\b|ZmqPGM_NEW\(' zmq_pgm/src; rg -n 'memAlloc|mallocN|memFree|libc|malloc\(' arc/zmq/004_zmq_pgm/index.md | head -10
        ZmAssert(n > 0);
        ZmAssert(k > 0);
    
        this->n    = n;
        this->k    = k;
        GM.length(unsigned(n) * k, true);
        RM.length(unsigned(k) * k, true);
    
    /* alpha = root of primitive polynomial of degree m
     *                 ( 1 + x² + x³ + x⁴ + x⁸ )
     *
     * V = Vandermonde matrix of k rows and n columns.
     *
     * Be careful, Harry!
     */
    #ifdef USE_MALLOC_MATRIX
        GF8* V = ZmqPGM_NEW0 (GF8, n * k);
    #else
        auto VStorage = ZmScratch(GF8, unsigned(n) * k);
        GF8* V = VStorage.data();
        memset (V, 0, n * k);
    #endif
        GF8* p = V + k;
        V[0] = 1;
        for (uint_fast8_t j = 0; j < (n - 1); j++)
        {
            for (uint_fast8_t i = 0; i < k; i++)
            {
    /* the {i, j} entry of V_{k,n} is v_{i,j} = α^^(i×j),
     * where 0 <= i <= k - 1 and 0 <= j <= n - 1.
     */
    zmq_pgm/src/ZmqPGMReceiver.cc:1026:    if (ZuUnlikely(memGcFriendly))
    zmq_pgm/src/ZmqPGMReceiver.cc:1126:    if (ZuUnlikely(memGcFriendly))
    zmq_pgm/src/ZmqPGMMem.cc:39:bool memGcFriendly  = false;
    zmq_pgm/src/ZmqPGMMem.cc:134:        memGcFriendly = true;
    zmq_pgm/src/ZmqPGMMem.cc:175:mallocN (
    zmq_pgm/src/ZmqPGMMem.cc:248:memdup (
    zmq_pgm/src/ZmqPGMMem.cc:267:memResize (
    zmq_pgm/src/ZmqPGMPacketBuf.hh:261:    if (ZuUnlikely(memGcFriendly)) {
    zmq_pgm/src/ZmqPGMTxWindow.cc:309:    if (ZuUnlikely(memGcFriendly)) {
    zmq_pgm/src/ZmqPGMMem.hh:38:extern bool memGcFriendly;
    zmq_pgm/src/ZmqPGMMem.hh:41:void* mallocN (const size_t, const size_t) __attribute__((malloc)) __attribute__((alloc_size(1,
    zmq_pgm/src/ZmqPGMMem.hh:46:void* memdup (const void*, const size_t) __attribute__((malloc));
    zmq_pgm/src/ZmqPGMMem.hh:47:void* memResize (void*, const size_t) ;
    zmq_pgm/src/ZmqPGMMem.hh:52:#define ZmqPGM_NEW(struct_type, n_structs) \
    zmq_pgm/src/ZmqPGMMem.hh:53:    ((struct_type*)mallocN ((size_t)sizeof(struct_type), (size_t)(n_structs)))
    zmq_pgm/src/ZmqPGMRxWindow.cc:1186:    if (ZuUnlikely(memGcFriendly)) {
    ✓ • 0ms

## Assistant

Because the OpenPGM allocation migration was incomplete.

[Stage 6](arc/zmq/004_zmq_pgm/index.md#L291) migrated peers, sockets, windows, packets and setup nodes to named Z heaps, but left the upstream allocation infrastructure in place.

| Wrapper | Current use |
|---|---|
| `mallocN`, `memdup`, `memResize` | No remaining callers |
| `memAlloc` | String duplication and platform-specific helpers |
| `memAllocZero` | Node address storage |
| `malloc0N` | Interface enumeration and legacy conditional paths |
| `memFree` | Corresponding releases |

These wrappers still delegate to libc, bypassing Z’s tunable heaps. `ZmqPGMMem.cc` also retains OpenPGM’s `PGM_DEBUG=gc-friendly` machinery.

**There’s no architectural justification for retaining this layer.** It should be eliminated, with live allocations migrated to appropriate Z storage and matching ownership, and dead compatibility paths removed. The previous integration verification missed this.

## User

delete it

## Assistant

I’ll remove the OpenPGM memory layer, trace the remaining allocation and release pairs, and check the module build and tests.

## Activity

    $ git status --short; rg -n 'ZmqPGMMem|memGcFriendly|memInit|memShutdown|dupenvS|dupString|memFree|memAlloc|ZmqPGM_NEW|USE_MALLOC_MATRIX' zmq_pgm/src; rg -n 'ZmVHeap|ZmHeap|ZmScratch' zmq_pgm/src | head -45; rg '^#' docs/framework.md | grep -iE 'alloc|heap|string|storage|own|scratch'; ls zmq_pgm/{,docs/}GUIDELINES.md; head -35 docs/guidelines.md; head -20 docs/cpp.md; head -20 docs/style.md; head -20 skills/z-skills/SKILL.md
     M arc/zmq/index.md
     M zmq_pgm/PROVENANCE.md
     M zmq_pgm/src/CMakeLists.txt
     M zmq_pgm/src/ZmqPGMCPU.cc
     M zmq_pgm/src/ZmqPGMChecksum.cc
     D zmq_pgm/src/ZmqPGMConfig.hh.in
     M zmq_pgm/src/ZmqPGMEngine.cc
     M zmq_pgm/src/ZmqPGMError.cc
     M zmq_pgm/src/ZmqPGMGSI.cc
     M zmq_pgm/src/ZmqPGMGaloisTables.cc
     M zmq_pgm/src/ZmqPGMGetIfAddrs.cc
     M zmq_pgm/src/ZmqPGMGetNetByName.cc
     M zmq_pgm/src/ZmqPGMGetNodeAddr.cc
     M zmq_pgm/src/ZmqPGMHistogram.cc
     M zmq_pgm/src/ZmqPGMIF.cc
     M zmq_pgm/src/ZmqPGMIndexToAddr.cc
     M zmq_pgm/src/ZmqPGMIndexToName.cc
     M zmq_pgm/src/ZmqPGMInetLnaOf.cc
     M zmq_pgm/src/ZmqPGMInetNetwork.cc
     M zmq_pgm/src/ZmqPGMMD5.cc
     M zmq_pgm/src/ZmqPGMMem.cc
     M zmq_pgm/src/ZmqPGMNameToIndex.cc
     M zmq_pgm/src/ZmqPGMNet.cc
     M zmq_pgm/src/ZmqPGMPacketBuf.cc
     M zmq_pgm/src/ZmqPGMPacketParse.cc
     M zmq_pgm/src/ZmqPGMPacketTest.cc
     M zmq_pgm/src/ZmqPGMRateControl.cc
     M zmq_pgm/src/ZmqPGMReceiver.cc
     M zmq_pgm/src/ZmqPGMRecv.cc
     M zmq_pgm/src/ZmqPGMReedSolomon.cc
     M zmq_pgm/src/ZmqPGMRxWindow.cc
     M zmq_pgm/src/ZmqPGMSecurity_.hh
     M zmq_pgm/src/ZmqPGMSockaddr.cc
     M zmq_pgm/src/ZmqPGMSocket.cc
     M zmq_pgm/src/ZmqPGMSource.cc
     M zmq_pgm/src/ZmqPGMTSI.cc
     M zmq_pgm/src/ZmqPGMTimer.cc
     M zmq_pgm/src/ZmqPGMTxWindow.cc
     M zmq_pgm/src/ZmqPGMVersion.cc
     M zmq_pgm/src/ZmqPGMWsaError.cc
    ?? arc/zmq/009_pgm_build_config/
    zmq_pgm/src/ZmqPGMEngine.cc:32:#include "ZmqPGMMem_.hh"
    zmq_pgm/src/ZmqPGMEngine.cc:65:    memInit();
    zmq_pgm/src/ZmqPGMEngine.cc:104:    memShutdown();
    zmq_pgm/src/ZmqPGMEngine.cc:129:    memShutdown();
    zmq_pgm/src/ZmqPGMFramework_.hh:39:#include "ZmqPGMMem.hh"
    zmq_pgm/src/ZmqPGMMem_.hh:22:#ifndef ZmqPGMMem__HH
    zmq_pgm/src/ZmqPGMMem_.hh:23:#define ZmqPGMMem__HH
    zmq_pgm/src/ZmqPGMMem_.hh:29: void memInit (void);
    zmq_pgm/src/ZmqPGMMem_.hh:30: void memShutdown (void);
    zmq_pgm/src/ZmqPGMMem_.hh:34:#endif /* ZmqPGMMem__HH */
    zmq_pgm/src/ZmqPGMPacketBuf.hh:40:#include "ZmqPGMMem.hh"
    zmq_pgm/src/ZmqPGMPacketBuf.hh:261:    if (ZuUnlikely(memGcFriendly)) {
    zmq_pgm/src/ZmqPGMMem.hh:22:#ifndef ZmqPGMMem_HH
    zmq_pgm/src/ZmqPGMMem.hh:23:#define ZmqPGMMem_HH
    zmq_pgm/src/ZmqPGMMem.hh:38:extern bool memGcFriendly;
    zmq_pgm/src/ZmqPGMMem.hh:40:void* memAlloc (const size_t) __attribute__((malloc)) __attribute__((alloc_size(1)));
    zmq_pgm/src/ZmqPGMMem.hh:43:void* memAllocZero (const size_t) __attribute__((malloc)) __attribute__((alloc_size(1)));
    zmq_pgm/src/ZmqPGMMem.hh:48:void memFree (void*);
    zmq_pgm/src/ZmqPGMMem.hh:52:#define ZmqPGM_NEW(struct_type, n_structs) \
    zmq_pgm/src/ZmqPGMMem.hh:54:#define ZmqPGM_NEW0(struct_type, n_structs) \
    zmq_pgm/src/ZmqPGMMem.hh:58:inline char* dupString(const char* text)
    zmq_pgm/src/ZmqPGMMem.hh:62:    return static_cast<char*>(memcpy(memAlloc(bytes), text, bytes));
    zmq_pgm/src/ZmqPGMMem.hh:67:#endif /* ZmqPGMMem_HH */
    zmq_pgm/src/ZmqPGMGetNetByName.cc:65:        err = dupenvS (&netdb, &envlen, "PGM_NETDB");
    zmq_pgm/src/ZmqPGMGetNetByName.cc:67:            netdb = dupString (PATH_NETWORKS);
    zmq_pgm/src/ZmqPGMGetNetByName.cc:82:            netdb = dupString (expanded);
    zmq_pgm/src/ZmqPGMGetNetByName.cc:286:    err = dupenvS (&netdb, &envlen, "PGM_NETDB");
    zmq_pgm/src/ZmqPGMTxWindow.cc:309:    if (ZuUnlikely(memGcFriendly)) {
    zmq_pgm/src/ZmqPGMReceiver.cc:1026:    if (ZuUnlikely(memGcFriendly))
    zmq_pgm/src/ZmqPGMReceiver.cc:1126:    if (ZuUnlikely(memGcFriendly))
    zmq_pgm/src/ZmqPGMRxWindow.cc:1186:    if (ZuUnlikely(memGcFriendly)) {
    zmq_pgm/src/ZmqPGMReedSolomon.cc:417:#ifdef USE_MALLOC_MATRIX
    zmq_pgm/src/ZmqPGMReedSolomon.cc:418:    GF8* V = ZmqPGM_NEW0 (GF8, n * k);
    zmq_pgm/src/ZmqPGMReedSolomon.cc:456:#ifdef USE_MALLOC_MATRIX
    zmq_pgm/src/ZmqPGMReedSolomon.cc:457:    memFree (V);
    zmq_pgm/src/CMakeLists.txt:19:  ZmqPGMMem.cc
    zmq_pgm/src/ZmqPGMSecurity_.hh:159:dupenvS (char **buffer, size_t *count, const char* name)
    zmq_pgm/src/ZmqPGMSecurity_.hh:169:    *buffer = dupString (val);
    zmq_pgm/src/ZmqPGMSecurity_.hh:182:    *buffer = dupString (pValue);
    zmq_pgm/src/ZmqPGMNameToIndex.cc:48:    return memAlloc (n_bytes);
    zmq_pgm/src/ZmqPGMNameToIndex.cc:61:    memFree (mem);
    zmq_pgm/src/ZmqPGMMem.cc:30:#include "ZmqPGMMem_.hh"
    zmq_pgm/src/ZmqPGMMem.cc:39:bool memGcFriendly  = false;
    zmq_pgm/src/ZmqPGMMem.cc:115:memInit (void)
    zmq_pgm/src/ZmqPGMMem.cc:127:    const errno_t err = dupenvS (&env, &envlen, "PGM_DEBUG");
    zmq_pgm/src/ZmqPGMMem.cc:130:        memFree (env);
    zmq_pgm/src/ZmqPGMMem.cc:134:        memGcFriendly = true;
    zmq_pgm/src/ZmqPGMMem.cc:138:memShutdown (void)
    zmq_pgm/src/ZmqPGMMem.cc:150:memAlloc (
    zmq_pgm/src/ZmqPGMMem.cc:193:    return memAlloc(bytes);
    zmq_pgm/src/ZmqPGMMem.cc:197:memAllocZero (
    zmq_pgm/src/ZmqPGMMem.cc:257:        new_mem = memAlloc (n_bytes);
    zmq_pgm/src/ZmqPGMMem.cc:276:memFree (
    zmq_pgm/src/ZmqPGMGetNodeAddr.cc:106:        na = static_cast<struct addrinfo*>(memAllocZero (na_len));
    zmq_pgm/src/ZmqPGMGetNodeAddr.cc:252:    na = static_cast<struct addrinfo*>(memAllocZero (na_len));
    zmq_pgm/src/ZmqPGMGetNodeAddr.cc:267:    memFree (res);
    zmq_pgm/src/ZmqPGMGetIfAddrs.cc:424:    struct IfAddrsStorage* ifa = ZmqPGM_NEW0 (struct IfAddrsStorage, if_count);
    zmq_pgm/src/ZmqPGMGetIfAddrs.cc:533:    return memAlloc (n_bytes);
    zmq_pgm/src/ZmqPGMGetIfAddrs.cc:546:    memFree (mem);
    zmq_pgm/src/ZmqPGMGetIfAddrs.cc:638:    struct IfAddrsStorage* ifa = ZmqPGM_NEW0 (struct IfAddrsStorage, n);
    zmq_pgm/src/ZmqPGMGetIfAddrs.cc:786:    struct IfAddrsStorage* ifa = ZmqPGM_NEW0 (struct IfAddrsStorage, n);
    zmq_pgm/src/ZmqPGMGetIfAddrs.cc:1064:    struct IfAddrsStorage* ifa = ZmqPGM_NEW0 (struct IfAddrsStorage, n);
    zmq_pgm/src/ZmqPGMGetIfAddrs.cc:1140:    memFree (ifa);
    zmq_pgm/src/ZmqPGM_.hh:23:class PGM : public ZmHeap<PGM>, public Protocol {
    zmq_pgm/src/ZmqPGM_.hh:24:friend inline ZuStringT<"Zmq.PGM"> ZmHeapID(PGM *);
    zmq_pgm/src/ZmqPGMSocket.hh:62:struct AddrInfo : ZmHeap<AddrInfo> {
    zmq_pgm/src/ZmqPGMSocket.hh:63:    friend ZuStringT<"Zmq.PGM.AddrInfo"> ZmHeapID(AddrInfo*);
    zmq_pgm/src/ZmqPGMFramework_.hh:29:#include <zof/ZmScratch.hh>
    zmq_pgm/src/ZmqPGMHistogram.cc:205:    auto snapshot_countsStorage = ZmScratch(Count, sample.counts_len);
    zmq_pgm/src/ZmqPGMPacketBuf.hh:34:#include <zof/ZmVHeap.hh>
    zmq_pgm/src/ZmqPGMPacketBuf.hh:244:using PacketHeap = ZmVHeap<"Zmq.PGM.Packet", ZmVHeap_DefltMin,
    zmq_pgm/src/ZmqPGMPacketBuf.hh:245:    ZmVHeap_DefltMax, alignof(PacketBuf)>;
    zmq_pgm/src/ZmqPGMRxWindow.cc:1304:    auto tg_skbsStorage = ZmScratch(struct PacketBuf*, rs.n);
    zmq_pgm/src/ZmqPGMRxWindow.cc:1306:    auto tg_dataStorage = ZmScratch(GF8*, rs.n);
    zmq_pgm/src/ZmqPGMRxWindow.cc:1308:    auto tg_optsStorage = ZmScratch(GF8*, rs.n);
    zmq_pgm/src/ZmqPGMRxWindow.cc:1310:    auto offsetsStorage = ZmScratch(uint8_t, rs.k);
    zmq_pgm/src/ZmqPGMReedSolomon.cc:197:    auto pivot_rowsStorage = ZmScratch(uint8_t, n);
    zmq_pgm/src/ZmqPGMReedSolomon.cc:199:    auto pivot_colsStorage = ZmScratch(uint8_t, n);
    zmq_pgm/src/ZmqPGMReedSolomon.cc:201:    auto pivotsStorage = ZmScratch(bool, n);
    zmq_pgm/src/ZmqPGMReedSolomon.cc:205:    auto identityStorage = ZmScratch(GF8, n);
    zmq_pgm/src/ZmqPGMReedSolomon.cc:335:    auto PStorage = ZmScratch(GF8, n);
    zmq_pgm/src/ZmqPGMReedSolomon.cc:345:    auto alphaStorage = ZmScratch(GF8, n);
    zmq_pgm/src/ZmqPGMReedSolomon.cc:362:    auto bStorage = ZmScratch(GF8, n);
    zmq_pgm/src/ZmqPGMReedSolomon.cc:420:    auto VStorage = ZmScratch(GF8, unsigned(n) * k);
    zmq_pgm/src/ZmqPGMReedSolomon.cc:534:    auto workspace = ZmScratch(GF8, workspaceSize);
    zmq_pgm/src/ZmqPGMError.hh:90:struct Error : ZmHeap<Error> {
    zmq_pgm/src/ZmqPGMError.hh:91:    friend ZuStringT<"Zmq.PGM.Error"> ZmHeapID(Error*);
    zmq_pgm/src/ZmqPGMRxWindow_.hh:35:struct RxWindow : ZmHeap<RxWindow> {
    zmq_pgm/src/ZmqPGMRxWindow_.hh:36:    friend ZuStringT<"Zmq.PGM.RxWindow"> ZmHeapID(RxWindow*);
    zmq_pgm/src/ZmqPGMTxWindow.cc:495:    auto srcStorage = ZmScratch(const GF8*, rs.k);
    zmq_pgm/src/ZmqPGMTxWindow.cc:573:        auto opt_srcStorage = ZmScratch(const GF8*, rs.k);
    zmq_pgm/src/ZmqPGMTxWindow_.hh:31:struct TxWindow : ZmHeap<TxWindow> {
    zmq_pgm/src/ZmqPGMTxWindow_.hh:32:    friend ZuStringT<"Zmq.PGM.TxWindow"> ZmHeapID(TxWindow*);
    zmq_pgm/src/ZmqPGMSocket_.hh:47:struct Socket : ZmHeap<Socket> {
    zmq_pgm/src/ZmqPGMSocket_.hh:48:    friend ZuStringT<"Zmq.PGM.Socket"> ZmHeapID(Socket*);
    ### Strings
    ### Storage and lifetime
    #### Timer Teardown
    ls: cannot access 'zmq_pgm/GUIDELINES.md': No such file or directory
    ls: cannot access 'zmq_pgm/docs/GUIDELINES.md': No such file or directory
    # Z framework engineering principles
    
    Part of the repository guidance mapped in [AGENTS.md](../AGENTS.md).
    Read before code changes; consult the map for task-specific rules.
    
    **Act as a principal software engineer who is a leading global expert
    in performance-oriented low-latency C++ systems and network programming.**
    
    ## Target systems
    - compilers: current gcc, clang
    - CPU: x64 intel/amd, ARM
    - OS: linux, windows
    
    ## General principles
    - time-to-market / engineering velocity is less important than:
      - design/implementation integrity
      - run-time performance
    - latency is more important than throughput
    - copying and heap memory allocations are minimized
      - where heap allocations are necessary, they use tunable heaps, except for
        objects managed by `ZmSingleton` or `ZmSpecific`
    - dependent compatibility is a non-goal unless otherwise directed
      - propagate breaking API changes to dependent code
      - do not use shims, forwarders or other such techniques for legacy compatibility purposes
    - software must be capable of running 24x7 indefinitely without process kill
      - prohibit monotonically growing memory consumption
      - all long-lived containers must be actively garbage collected
    - shutdown/teardown must be graceful and clean of leaks
    - no background garbage collection or scanning for GC
      - garbage collection must be deterministic, timely and not timer-based
    - intrusive reference counting and container nodes
    - sharding:
      - controlled thread creation
      - threads dedicated to specific work and thread-affined data
      - fast inter-thread communication with ring buffers
    # C++ language and portability
    
    Part of the repository guidance mapped in [AGENTS.md](../AGENTS.md).
    
    ## Use of C++ language
    ### Core language
    - Compile as GNU C++2b
    - DO NOT USE:
      - C++ concepts or `requires`
      - anonymous namespaces in `.cc` files (use file-scope `static`)
      - non-specific capture packs `[&]` or `[=]`
        - Preserve each capture mode when naming captures. For a lambda using only
          `span` by reference, change `[&]` to `[&span]`. A borrowed view can
          still refer to the original storage when the view itself is copied.
      - `enum class`, `enum T`, or `enum : T`
      - constant macros like `UINT64_C(x)` (use `uint64_t(x)` instead)
    - Use advanced C++ where it is expressive and efficient
      - Where C and C++ offer the same facility, prefer the C form:
        - Example: `#include <string.h>`, not `<cstring>`.
        - Where C99 conflicts with C++, use the GNU C++2b form.
    # Code layout and naming
    
    Part of the repository guidance mapped in [AGENTS.md](../AGENTS.md).
    
    ## Code style
    ### Header layout
    - Library headers must follow this skeleton (`[header]`: `ZuString`, `ZhttpQPack`; `[component]`: `Zu`, `Zhttp`):
      ```
      //  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
      //  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2
    
      // (c) Copyright [year] [author]
      // This code is licensed by the MIT license (see LICENSE for details)
    
      // [title and brief description of header]
    
      #ifndef [header]_HH
      #define [header]_HH
    
      #ifndef [component]Lib_HH
    ---
    name: z-skills
    description: Select a repository development skill when a user asks which Z workflow fits a task or where to find its instructions.
    ---
    
    # Find a Z development skill
    
    Match the requested outcome to a row and open that skill’s `SKILL.md`. Follow
    its links as the work requires them. For a question about which skill to use,
    give the matching file and explain when to use it. For a request to do the
    work, follow the selected skill within the requested scope.
    
    | When the user wants to… | Read |
    | --- | --- |
    | Trace current behavior or establish an EGM directory contract | [discovery](../discovery/SKILL.md) |
    | Turn a goal into agreed requirements | [requirements](../requirements/SKILL.md) |
    | Draft a plan or run a design review | [planning](../planning/SKILL.md) |
    | Port a C library to C++ and vertically integrate it into Z in verified stages | [import-c-library](../import-c-library/SKILL.md) |
    | Define slice boundaries, dependencies, and acceptance criteria | [project-constraints](../project-constraints/SKILL.md) |
    | Resolve open questions or simplify an existing plan | [planning-clarification](../planning-clarification/SKILL.md) |
    ✓ • 0ms

## Activity

    $ cd zmq_pgm/src; rg -C4 memGcFriendly --glob '!ZmqPGMMem*'; sed -n '30,105p;275,330p' ZmqPGMGetNetByName.cc; tail -50 ZmqPGMSecurity_.hh; rg -n '^#|IfAddrsStorage|\b(alloc|free)' ZmqPGMGetIfAddrs.cc | tail -105; head -105 ZmqPGMNameToIndex.cc; rg -n 'na_len|addrinfo|free' ZmqPGMGetNodeAddr.cc; rg 'alloc\(|free\(' ../../zm/src/ZmVHeap.hh; rg -n 'mem\.h|Mem|mem.c' ../PROVENANCE.md; sed -n '/### Storage and lifetime/,+19p' ../../docs/framework.md; head -15 ../../docs/io.md; head -12 ../../docs/testing.md; head -12 ../../docs/build.md
    ZmqPGMReceiver.cc-        tpdu_length += sizeof(struct Nak6) - sizeof(struct Nak);
    ZmqPGMReceiver.cc-    auto backing = wireBuffer(tpdu_length, false);
    ZmqPGMReceiver.cc-    if (!backing) return false;
    ZmqPGMReceiver.cc-    buf = reinterpret_cast<char*>(backing->data());
    ZmqPGMReceiver.cc:    if (ZuUnlikely(memGcFriendly))
    ZmqPGMReceiver.cc-        memset (buf, 0, tpdu_length);
    ZmqPGMReceiver.cc-    header = (struct Header*)buf;
    ZmqPGMReceiver.cc-    nak  = (struct Nak *)(header + 1);
    ZmqPGMReceiver.cc-    nak6 = (struct Nak6*)(header + 1);
    --
    ZmqPGMReceiver.cc-        tpdu_length += sizeof(struct Opt6PgmccFeedback) - sizeof(struct OptPgmccFeedback);
    ZmqPGMReceiver.cc-    auto backing = wireBuffer(tpdu_length, false);
    ZmqPGMReceiver.cc-    if (!backing) return false;
    ZmqPGMReceiver.cc-    buf = reinterpret_cast<char*>(backing->data());
    ZmqPGMReceiver.cc:    if (ZuUnlikely(memGcFriendly))
    ZmqPGMReceiver.cc-        memset (buf, 0, tpdu_length);
    ZmqPGMReceiver.cc-    header = (struct Header*)buf;
    ZmqPGMReceiver.cc-    ack = (struct Ack*)(header + 1);
    ZmqPGMReceiver.cc-    memcpy (header->gsi, &source->tsi.gsi, sizeof(GSI));
    --
    ZmqPGMPacketBuf.hh-    skb->truesize = size + sizeof(PacketBuf);
    ZmqPGMPacketBuf.hh-    skb->ref();
    ZmqPGMPacketBuf.hh-    skb->head = skb->data = skb->tail = skb + 1;
    ZmqPGMPacketBuf.hh-    skb->end = static_cast<char*>(skb->data) + size;
    ZmqPGMPacketBuf.hh:    if (ZuUnlikely(memGcFriendly)) {
    ZmqPGMPacketBuf.hh-        memset(skb->head, 0, size);
    ZmqPGMPacketBuf.hh-        skb->zero_padded = 1;
    ZmqPGMPacketBuf.hh-    }
    ZmqPGMPacketBuf.hh-    return skb;
    --
    ZmqPGMTxWindow.cc-        ZmqPGM_HISTOGRAM_COUNTS("Tx.NakEliminationCount", state->nak_elimination_count);
    ZmqPGMTxWindow.cc-    }
    ZmqPGMTxWindow.cc-
    ZmqPGMTxWindow.cc-/* remove reference to skb */
    ZmqPGMTxWindow.cc:    if (ZuUnlikely(memGcFriendly)) {
    ZmqPGMTxWindow.cc-        const uint_fast32_t index_ = slotIndex(skb->sequence);
    ZmqPGMTxWindow.cc-        slots[index_].packet = NULL;
    ZmqPGMTxWindow.cc-    }
    ZmqPGMTxWindow.cc-    skb->release();
    --
    ZmqPGMRxWindow.cc-    ZmAssert(NULL != skb);
    ZmqPGMRxWindow.cc-    unlink(skb);
    ZmqPGMRxWindow.cc-    byte_size -= skb->len;
    ZmqPGMRxWindow.cc-/* remove reference to skb */
    ZmqPGMRxWindow.cc:    if (ZuUnlikely(memGcFriendly)) {
    ZmqPGMRxWindow.cc-        const uint_fast32_t index_ = slotIndex(skb->sequence);
    ZmqPGMRxWindow.cc-        slots[index_].packet = NULL;
    ZmqPGMRxWindow.cc-    }
    ZmqPGMRxWindow.cc-    skb->release();
    namespace Zmq::PGMImpl {
    
    //#define GETNETBYNAME_DEBUG
    
    /* locals */
    
    #define MAXALIASES    35
    
    #ifndef _WIN32
    #    define PATH_NETWORKS    "/etc/networks"
    #else
    /* NB: 32-bit applications may read %systemroot%\SysWOW64\drivers\etc */
    #    define PATH_NETWORKS    "%systemroot%\\system32\\drivers\\etc\\networks"
    #endif
    static FILE* netfh = NULL;
    static char line[BUFSIZ+1];
    static char *net_aliases[MAXALIASES];
    static struct NetEntry net;
    
    static void compatSetnetent (void);
    static struct NetEntry *compatGetnetent (void);
    static void compatEndnetent (void);
    static struct NetEntry* compatGetnetbyname (const char*);
    
    
    static
    void
    compatSetnetent (void)
    {
        if (NULL == netfh) {
            char*    netdb;
            size_t    envlen;
            errno_t err;
    
    /* permit path override */
            err = dupenvS (&netdb, &envlen, "PGM_NETDB");
            if (0 != err || 0 == envlen) {
                netdb = dupString (PATH_NETWORKS);
            }
    #ifdef _WIN32
        {
            char expanded[MAX_PATH];
            if (0 == ExpandEnvironmentStrings ((LPCTSTR)netdb, (LPTSTR)expanded,
              sizeof (expanded))) {
                const DWORD save_errno = GetLastError();
                char winstr[1024];
                ZmqPGM_WARN (ZmqPGM_TR("Cannot expand netdb path \"%s\": %s"),
                      netdb,
                      winStrerror (winstr, sizeof (winstr), save_errno));
    /* fall through on original string */
            } else {
                free (netdb);
                netdb = dupString (expanded);
            }
        }
    #endif
            err = fopenS (&netfh, netdb, "r");
            if (0 != err) {
                char errbuf[1024];
                ZmqPGM_WARN (ZmqPGM_TR("Opening netdb file \"%s\" failed: %s"),
                      netdb,
                      strerrorS (errbuf, sizeof (errbuf), err));
            }
    
            free (netdb);
    
        } else {
            rewind (netfh);
        }
    }
    
    static
    void
    compatEndnetent (void)
    {
        if (NULL != netfh) {
    
    struct NetEntry*
    getnetbyname (
        const char*    name
        )
    {
    #ifdef HAVE_GETNETENT
        char*   netdb;
        size_t  envlen;
        errno_t err;
    
        err = dupenvS (&netdb, &envlen, "PGM_NETDB");
        free (netdb);
        if (0 != err || 0 == envlen) {
    /* default use native implementation */
            return nativeGetnetbyname (name);
        }
    #endif
        return compatGetnetbyname (name);
    }
    
    /* eof */
    
    } // namespace Zmq::PGMImpl
    fopenS (FILE **pFile, const char *filename, const char *mode)
    {
    #ifndef _CRT_SECURE_NO_WARNINGS
        FILE* stream;
    
        if (NULL == (stream = fopen (filename, mode)))
            return errno;
        *pFile = stream;
        return 0;
    #else
        return fopen_s (pFile, filename, mode);
    #endif
    }
    
    /* Security-only APIs */
    
    static inline
    errno_t
    dupenvS (char **buffer, size_t *count, const char* name)
    {
    #ifndef _CRT_SECURE_NO_WARNINGS
        const char *val = getenv (name);
    /* not found */
        if (NULL == val) {
            *buffer = NULL;
            *count = 0;
            return 0;
        }
        *buffer = dupString (val);
    /* out of memory */
        if (NULL == *buffer) {
            *buffer = NULL;
            *count = 0;
            return errno;    /* ENOMEM */
        }
        *count = strlen (*buffer) + 1;
        return 0;
    #else
        char *pValue;
        const errno_t err = _dupenv_s (&pValue, count, name);
        if (err) return err;
        *buffer = dupString (pValue);
        free (pValue);
        return err;
    #endif /* _CRT_SECURE_NO_WARNINGS */
    }
    
    } // namespace Zmq::PGMImpl
    
    #endif /* ZmqPGMSecurity__HH */
    16: * This library is free software; you can redistribute it and/or
    31:#include <errno.h>
    32:#ifdef HAVE_GETIFADDRS
    33:#    include <sys/types.h>
    34:#    include <ifaddrs.h>
    35:#endif
    36:#if defined( __CYGWIN__ )
    37:#    include <sys/ioctl.h>
    38:#endif
    39:#if defined( __sun )
    40:#    include <sys/sockio.h>
    41:#endif
    42:#if defined( _AIX )
    43:#    include <sys/ioctl.h>
    44:#endif
    45:#if defined( _WIN32 )
    46:#    include <ws2tcpip.h>
    47:#    include <iphlpapi.h>        /* must be after Winsock2.h on early SDKs */
    48:#endif
    49:#include "ZmqPGMI18n_.hh"
    50:#include "ZmqPGMFramework_.hh"
    57:struct IfAddrsStorage
    66:#define MAX_TRIES        3
    67:#ifdef _WIN32
    68:/* MSDN(GetAdaptersAddresses Function) recommends pre-allocating a 15KB
    72:#    define DEFAULT_BUFFER_SIZE    15000
    73:#else
    74:#    define DEFAULT_BUFFER_SIZE    4096
    75:#endif
    77:#ifdef SIOCGLIFCONF
    148:    lifc.lifc_buf    = alloca (lifc.lifc_len);
    187:    lifc6.lifc_buf     = alloca (lifc6.lifc_len);
    207:/* alloc a contiguous block for entire list */
    208:    struct IfAddrsStorage* ifa = calloc (nlifr, sizeof (struct IfAddrsStorage));
    211:    struct IfAddrsStorage* ift = ifa;
    249:#        ifdef HAVE_STRUCT_IFADDRS_IFR_NETMASK
    252:#        else
    255:#        endif
    265:            ift = (struct IfAddrsStorage*)(ift->_ifa.ifa_next);
    277:            ift = (struct IfAddrsStorage*)(ift->_ifa.ifa_next);
    310:#        ifdef HAVE_STRUCT_IFADDRS_IFR_NETMASK
    313:#        else
    316:#        endif
    342:#endif /* SIOCGLIFCONF */
    344:#ifdef SIOCGIFCONF
    389:#    ifdef HAVE_IPV6_SIOCGIFADDR
    421:#    endif /* HAVE_IPV6_SIOCGIFADDR */
    423:/* alloc a contiguous block for entire list */
    424:    struct IfAddrsStorage* ifa = ZmqPGM_NEW0 (struct IfAddrsStorage, if_count);
    425:    struct IfAddrsStorage* ift = ifa;
    426:    struct IfAddrsStorage* ift_prev = NULL;
    434:#ifdef HAVE_SOCKADDR_SA_LEN
    438:#endif
    442:#    ifdef HAVE_IPV6_SIOCGIFADDR
    444:#else
    446:#endif
    472:#    ifdef HAVE_STRUCT_IFADDRS_IFR_NETMASK
    475:#    else
    478:#    endif
    488:            ift = (struct IfAddrsStorage*)(ift->_ifa.ifa_next);
    491:#ifdef HAVE_SOCKADDR_SA_LEN
    493:#else
    495:#endif
    501:#    ifdef HAVE_IPV6_SIOCGIFADDR
    508:#    endif /* HAVE_IPV6_SIOCGIFADDR */
    520:#endif /* SIOCLIFCONF */
    522:#if defined(_WIN32)
    529:#    ifdef USE_HEAPALLOC
    532:#    else
    534:#    endif
    543:#    ifdef USE_HEAPALLOC
    545:#    else
    547:#    endif
    638:    struct IfAddrsStorage* ifa = ZmqPGM_NEW0 (struct IfAddrsStorage, n);
    639:    struct IfAddrsStorage* ift = ifa;
    680:                ift = (struct IfAddrsStorage*)(ift->_ifa.ifa_next);
    786:    struct IfAddrsStorage* ifa = ZmqPGM_NEW0 (struct IfAddrsStorage, n);
    787:    struct IfAddrsStorage* ift = ifa;
    840:#if defined( _WIN32 ) && ( _WIN32_WINNT >= 0x0600 )
    849:#define IN6_IS_ADDR_TEREDO(addr) \
    875:#else
    921:#define IN_LINKLOCAL(a)    ((((uint32_t) (a)) & 0xaffff0000) == 0xa9fe0000)
    979:#endif /* defined( _WIN32 ) && ( _WIN32_WINNT >= 0x0600 ) */
    993:#if defined( _WIN32) && ( _WIN32_WINNT >= 0x0600 )
    1001:#else
    1005:#endif
    1029:                ift = (struct IfAddrsStorage*)(ift->_ifa.ifa_next);
    1039:#endif /* _WIN32 */
    1040:#if defined( HAVE_GETIFADDRS )
    1064:    struct IfAddrsStorage* ifa = ZmqPGM_NEW0 (struct IfAddrsStorage, n);
    1065:    struct IfAddrsStorage* ift = ifa;
    1096:            ift = (struct IfAddrsStorage*)(ift->_ifa.ifa_next);
    1099:    freeifaddrs (_ifap);
    1103:#endif /* HAVE_GETIFADDRS */
    1120:#if defined( HAVE_GETIFADDRS )
    1122:#elif defined( _WIN32 )
    1124:#elif defined( SIOCGLIFCONF )
    1126:#elif defined( SIOCGIFCONF )
    1128:#else
    1129:#    error "Unsupported interface enumeration on this platform."
    1130:#endif /* !HAVE_GETIFADDRS */
    1134:freeifaddrs (
    /* vim:ts=8:sts=8:sw=4:noai:noexpandtab
     *
     * Interface name to interface index function.  Defined as part of RFC2553
     * for IPv6 basic socket extensions.
     *
     * Copyright (c) 2006-2011 Miru Limited.
     *
     * This library is free software; you can redistribute it and/or
     * modify it under the terms of the GNU Lesser General Public
     * License as published by the Free Software Foundation; either
     * version 2.1 of the License, or (at your option) any later version.
     *
     * This library is distributed in the hope that it will be useful,
     * but WITHOUT ANY WARRANTY; without even the implied warranty of
     * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
     * Lesser General Public License for more details.
     *
     * You should have received a copy of the GNU Lesser General Public
     * License along with this library; if not, write to the Free Software
     * Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
     */
    
    #ifdef _WIN32
    #    include <ws2tcpip.h>
    #    include <iphlpapi.h>
    #endif
    #include "ZmqPGMI18n_.hh"
    #include "ZmqPGMFramework_.hh"
    
    namespace Zmq::PGMImpl {
    
    //#define NAMETOINDEX_DEBUG
    
    #define MAX_TRIES        3
    #define DEFAULT_BUFFER_SIZE    4096
    
    
    #ifdef _WIN32
    static inline
    void*
    heapAlloc (
        const size_t    n_bytes
        )
    {
    #       ifdef USE_HEAPALLOC
        return HeapAlloc (GetProcessHeap(), HEAP_GENERATE_EXCEPTIONS, n_bytes);
    #    else
        return memAlloc (n_bytes);
    #    endif
    }
    
    static inline
    void
    heapFree (
        void*        mem
        )
    {
    #       ifdef USE_HEAPALLOC
        HeapFree (GetProcessHeap(), 0, mem);
    #    else
        memFree (mem);
    #    endif
    }
    
    /* Retrieve adapter index via name.
     * Wine edition:  First try GetAdapterIndex() then fallback to enumerating
     * adapters via GetAdaptersInfo().
     *
     * On error returns zero, no errors are defined.
     *
     * Requires Windows 2000 or Wine 1.0.
     */
    
    static
    unsigned                    /* type matching if_nametoindex() */
    getadaptersinfoNametoindex (
        const sa_family_t    iffamily,
        const char*        ifname
        )
    {
        if (!(NULL != ifname)) return 0;
    
        ZmAssert(AF_INET6 != iffamily);
    
        DWORD dwRet, ifIndex;
        ULONG ulOutBufLen = DEFAULT_BUFFER_SIZE;
        PIP_ADAPTER_INFO pAdapterInfo = NULL;
        PIP_ADAPTER_INFO pAdapter = NULL;
    
    /* loop to handle interfaces coming online causing a buffer overflow
     * between first call to list buffer length and second call to enumerate.
     */
        for (unsigned i = MAX_TRIES; i; i--)
        {
            ZmqPGM_LOG_DEBUG ("IP_ADAPTER_INFO buffer length %lu bytes.", ulOutBufLen);
            pAdapterInfo = (IP_ADAPTER_INFO*)heapAlloc (ulOutBufLen);
            dwRet = GetAdaptersInfo (pAdapterInfo, &ulOutBufLen);
            if (ERROR_BUFFER_OVERFLOW == dwRet) {
                heapFree (pAdapterInfo);
                pAdapterInfo = NULL;
            } else {
                break;
            }
        }
    
    11: * This library is free software; you can redistribute it and/or
    45:/* return node addresses, similar to getaddrinfo('..localmachine") on Win2003.
    54:    struct addrinfo** __restrict__ res,        /* return list of addresses */
    58:    struct addrinfo* na;
    59:    size_t na_len = 0;
    85:    struct addrinfo hints = {
    92:    int e = getaddrinfo (hostname, NULL, &hints, &result);
    94:/* NB: getaddrinfo may return multiple addresses, the sorting order of the
    103:            na_len += sizeof (struct addrinfo) + ai->ai_addrlen;
    106:        na = static_cast<struct addrinfo*>(memAllocZero (na_len));
    115:            struct addrinfo* t = (struct addrinfo*)(p);
    116:            p += sizeof (struct addrinfo);
    122:            t->ai_next    = (NULL == ai->ai_next) ? NULL : (struct addrinfo*)p;
    124:        freeaddrinfo (result);
    217:    freeifaddrs (ifap);
    239:    freeifaddrs (ifap);
    251:    na_len = sizeof (struct addrinfo) + sockaddrLen (ifa6->ifa_addr);
    252:    na = static_cast<struct addrinfo*>(memAllocZero (na_len));
    255:    na->ai_addr    = (struct sockaddr*)((char*)na + sizeof (struct addrinfo));
    257:    freeifaddrs (ifap);
    263:freenodeaddr (
    264:    struct addrinfo*    res
    283:    struct addrinfo *result, *res;
    295:        freenodeaddr (result);
    315:                freenodeaddr (result);
    325:            freenodeaddr (result);
    330:    freeifaddrs (ifap);
    331:    freenodeaddr (result);
      static void *alloc(size_t size) {
      static void free(const void *ptr, size_t size) {
      static void *valloc(size_t size) {
      static void vfree(const void *ptr_) {
        return Cache<I>::alloc();
        Cache<I>::free(const_cast<void *>(ptr));
    30:| `mem.c` | `ZmqPGMMem.cc` |
    85:| `include/impl/mem.h` | `ZmqPGMMem_.hh` |
    109:| `include/pgm/mem.h` | `ZmqPGMMem.hh` |
    ### Storage and lifetime
    - Use `ZmHeap` and `ZmVHeap` to adopt a recycling zero-overhead block allocator, with heap identification, telemetry and configurable tuning
      - Use `ZmHeap` for fixed-size concrete types, except objects managed by
        `ZmSingleton` or `ZmSpecific`, which do not require heap identification
        - Inherit the heap directly with the concrete type and tag its ID with ADL:
        ```
        class X : public ZmHeap<X> {
        friend inline ZuStringT<"X"> ZmHeapID(X *);
          ...
        };
        ```
        - Declare `friend inline ZuTrue ZmHeapSharded(X *);` for sharded heaps.
        - An omitted or empty ID disables recycling.
      - Use `ZmVHeap` for variable-sized dynamic allocations (strings, etc.)
    - Use `ZtScratch` for stack scratch with heap fallback; ensure the underlying array has appropriate heap identification.
    - Dependents of `ZmHeap`, `ZmVHeap`, `ZmScratch`, `ZtScratch`, and related
      heap or scratch allocators must not check allocation results for `nullptr`
      or use `if (!result)` failure branches. `ZmHeapFail` handles allocation
      failure; it is not a caller concern.
    - Use `ZtBuiltin` for builtin arrays with heap-allocation fallback.
    # I/O ownership and lifecycle
    
    Part of the repository guidance mapped in [AGENTS.md](../AGENTS.md).
    
    ## I/O errors
    All low-level I/O operations that can succeed, fail transiently and/or fail
    permanently should return plain `int` and use `Zi::OK`, `Zi::IOError`, `Zi::NotReady`,
    and the other enum values in `Zu::IO`; such functions should have a trailing
    optional parameter `ZeError *e = nullptr` for callers to retrieve the
    `ZeError` if desired.
    
    ## I/O sharding
    Every data member involved in I/O rx/tx should have one owning shard:
    
    - Rx-owned state is accessed only on the Rx thread.
    # Testing Z
    
    See [dependencies.md](dependencies.md) for build requirements and optional test
    peers. Both `zconfig.sh` and `zconfig.ps1` use the same selectors.
    
    | Directory | Purpose | Selector | CMake variable |
    | --- | --- | --- | --- |
    | `test/` | Unit tests and Z-to-Z integration tests | `--test-modules` | `Z_TEST_MODULES` |
    | `itest/` | Interoperability tests against independent implementations | `--itest-modules` | `Z_ITEST_MODULES` |
    | `interop/` | External peer tooling used by `itest/` | `--interop-modules` | `Z_INTEROP_MODULES` |
    | `bench/` | Benchmarks | `--benchmark-modules` | `Z_BENCHMARK_MODULES` |
    
    # Build, test, and development
    
    Part of the repository guidance mapped in [AGENTS.md](../AGENTS.md).
    
    ## Build system
    
    ### CMake migration
    
    Use a separate Ninja build directory and select the libraries with
    `Z_COMPONENTS`. Configure each compiler, build type, or sanitizer in its own
    directory. CMake owns the production and test dependency graph. Ninja executes
    it on Linux and Windows. The configuration scripts and presets place builds
    ✓ • 0ms

## Activity

    $ cd zmq_pgm/src; sed -n '50,66p;1040,$p' ZmqPGMGetIfAddrs.cc; tail -58 ZmqPGMNameToIndex.cc; sed -n '30,136p' ZmqPGMEngine.cc; sed -n '87,130p;243,270p' ZmqPGMGetNodeAddr.cc; rg -A20 'static void \*valloc' ../../zm/src/ZmVHeap.hh; rg -n 'ZmqPGMMem|PGM_DEBUG|HAVE_ALLOCA_H|HAVE_GETIFADDRS|USE_MALLOC_MATRIX' .. -g '!ext/**' -g '!**/ext/**' | head -35; rg 'mq_pgm' ../../cmake | head; rg -n 'zero_padded'
    #include "ZmqPGMFramework_.hh"
    
    namespace Zmq::PGMImpl {
    
    //#define GETIFADDRS_DEBUG
    
    /* locals */
    struct IfAddrsStorage
    {
        struct IfAddrs            _ifa;
        char                _name[IF_NAMESIZE];
        struct sockaddr_storage        _addr;
        struct sockaddr_storage        _netmask;
    };
    
    /* Number of attempts to try enumerating the interface list */
    #define MAX_TRIES        3
    #if defined( HAVE_GETIFADDRS )
    static
    bool
    getIfAddrsNative (
        struct IfAddrs** __restrict__    ifap,
        Error**           __restrict__    error
        )
    {
        struct ifaddrs *_ifap, *_ifa;
        const int e = getifaddrs (&_ifap);
        if (-1 == e) {
            char errbuf[1024];
            setError (error,
                    ZmqPGM_ERROR_DOMAIN_IF,
                    errorFromErrno (errno),
                    ZmqPGM_TR("getifaddrs failed: %s"),
                    strerrorS (errbuf, sizeof (errbuf), errno));
            return false;
        }
    
        int n = 0, k = 0;
        for (_ifa = _ifap; _ifa; _ifa = _ifa->ifa_next)
            ++n;
    
        struct IfAddrsStorage* ifa = ZmqPGM_NEW0 (struct IfAddrsStorage, n);
        struct IfAddrsStorage* ift = ifa;
        for (_ifa = _ifap; _ifa; _ifa = _ifa->ifa_next)
        {
    /* ensure IP adapter */
            if (NULL == _ifa->ifa_addr ||
                  (_ifa->ifa_addr->sa_family != AF_INET &&
                   _ifa->ifa_addr->sa_family != AF_INET6) )
            {
                continue;
            }
    
    /* address */
            ift->_ifa.ifa_addr = reinterpret_cast<struct sockaddr*>(&ift->_addr);
            memcpy (ift->_ifa.ifa_addr, _ifa->ifa_addr, sockaddrLen (_ifa->ifa_addr));
    
    /* name */
            ift->_ifa.ifa_name = ift->_name;
            strncpyS (ift->_ifa.ifa_name, IF_NAMESIZE, _ifa->ifa_name, _TRUNCATE);
    
    /* flags */
            ift->_ifa.ifa_flags = _ifa->ifa_flags;
    
    /* netmask */
            ift->_ifa.ifa_netmask =
                reinterpret_cast<struct sockaddr*>(&ift->_netmask);
            memcpy (ift->_ifa.ifa_netmask, _ifa->ifa_netmask,
              sockaddrLen (_ifa->ifa_netmask));
    
    /* next */
            if (k++ < (n - 1)) {
                ift->_ifa.ifa_next = (struct IfAddrs*)(ift + 1);
                ift = (struct IfAddrsStorage*)(ift->_ifa.ifa_next);
            }
        }
        freeifaddrs (_ifap);
        *ifap = (struct IfAddrs*)ifa;
        return true;
    }
    #endif /* HAVE_GETIFADDRS */
    
    /* returns TRUE on success setting ifap to a linked list of system interfaces,
     * returns FALSE on failure and sets error appropriately.
     */
    
    bool
    getIfAddrs (
        struct IfAddrs** __restrict__ ifap,
        Error**           __restrict__ error
        )
    {
        ZmAssert(NULL != ifap);
    
        ZmqPGM_LOG_DEBUG ("pgm_getifaddrs (ifap:%p error:%p)",
            (void*)ifap, (void*)error);
    
    #if defined( HAVE_GETIFADDRS )
        return getIfAddrsNative (ifap, error);
    #elif defined( _WIN32 )
        return getadaptersaddresses (ifap, error);
    #elif defined( SIOCGLIFCONF )
        return getlifaddrs (ifap, error);
    #elif defined( SIOCGIFCONF )
        return getIfAddrsNative (ifap, error);
    #else
    #    error "Unsupported interface enumeration on this platform."
    #endif /* !HAVE_GETIFADDRS */
    }
    
    void
    freeifaddrs (
        struct IfAddrs*    ifa
        )
    {
        if (!(NULL != ifa)) return;
    
        memFree (ifa);
    }
    
    /* eof */
    
    } // namespace Zmq::PGMImpl
            break;
        case ERROR_BUFFER_OVERFLOW:
            ZmqPGM_WARN (ZmqPGM_TR(
              "GetAdaptersAddresses repeatedly failed with ERROR_BUFFER_OVERFLOW"));
            if (pAdapterAddresses)
                heapFree (pAdapterAddresses);
            return 0;
        default:
            ZmqPGM_WARN (ZmqPGM_TR("GetAdaptersAddresses failed"));
            if (pAdapterAddresses)
                heapFree (pAdapterAddresses);
            return 0;
        }
    
        for (adapter = pAdapterAddresses;
            adapter;
            adapter = adapter->Next)
        {
            if (0 == strcmp (szAdapterName, adapter->AdapterName)) {
                ifIndex = AF_INET6 == iffamily ? adapter->Ipv6IfIndex : adapter->IfIndex;
                heapFree (pAdapterAddresses);
                return ifIndex;
            }
        }
    
        if (pAdapterAddresses)
            heapFree (pAdapterAddresses);
        return 0;
    }
    #endif /* _WIN32 */
    
    /* Retrieve interface index for a specified adapter name.
     * On error returns zero, no errors are defined.
     */
    
    unsigned                    /* type matching if_nametoindex() */
    ifNametoindex (
    #ifndef _WIN32
         const sa_family_t iffamily,
    #else
        const sa_family_t    iffamily,
    #endif
        const char*        ifname
        )
    {
        if (!(NULL != ifname)) return 0;
    
    #ifndef _WIN32
    /* Vista+ implements if_nametoindex for IPv6 */
        return if_nametoindex (ifname);
    #else
        return adapterNameToIndex (iffamily, ifname);
    #endif
    }
    
    /* eof */
    
    } // namespace Zmq::PGMImpl
    #include "ZmqPGMI18n_.hh"
    #include "ZmqPGMFramework_.hh"
    #include "ZmqPGMMem_.hh"
    #include "ZmqPGMEngine.hh"
    #include "ZmqPGMVersion.hh"
    
    namespace Zmq::PGMImpl {
    
    //#define ENGINE_DEBUG
    
    
    /* locals */
    static ZmAtomic<uint32_t> refCount     = 0;
    
    static CPU    cpu;
    
    bool
    init (
        Error**    error
        )
    {
        if (refCount.xchAdd(1) > 0)
            return true;
    
    /* capture run-time platform information */
        cpu.cpuid();
    
    /* initialise dependent modules */
    
        ZmqPGM_MINOR ("OpenPGM %d.%d.%d%s%s%s %s %s %s %s",
                majorVersion, minorVersion, microVersion,
                buildRevision ? " (" : "", buildRevision ? buildRevision :
                  "", buildRevision ? ")" : "",
                buildDate, buildTime, buildSystem, buildMachine);
    
        memInit();
    
    
    #ifdef _WIN32
        WORD wVersionRequested = MAKEWORD (2, 2);
        WSADATA wsaData;
        if (WSAStartup (wVersionRequested, &wsaData) != 0)
        {
            const int save_errno = WSAGetLastError ();
            setError (error,
                     ZmqPGM_ERROR_DOMAIN_ENGINE,
                     errorFromWsaErrno (save_errno),
                     ZmqPGM_TR("WSAStartup failure: %s"),
                     wsastrerror (save_errno));
            goto err_shutdown;
        }
    
        if (LOBYTE (wsaData.wVersion) != 2 || HIBYTE (wsaData.wVersion) != 2)
        {
            WSACleanup();
            setError (error,
                       ZmqPGM_ERROR_DOMAIN_ENGINE,
                       ZmqPGM_ERROR_FAILED,
                       ZmqPGM_TR("WSAStartup failed to provide requested version 2.2."));
            goto err_shutdown;
        }
    
    #else
        (void)error;
    #endif
    
    /* set preferred checksum algorithm */
        checksumInit (&cpu);
    
        return true;
    
    #ifdef _WIN32
    err_shutdown:
    
        memShutdown();
    
        --refCount;
        return false;
    #endif
    }
    
    /* returns TRUE on success, returns FALSE if an error occurred.
     */
    
    bool
    shutdown (void)
    {
    /* cannot use pgm_return_val_if_fail() as logging may not be started */
        if (0 == uint32_t(refCount))
            return false;
    
        if (refCount.xchSub(1) != 1)
            return true;
    
    
    #ifdef _WIN32
        WSACleanup();
    #endif
    
        memShutdown();
    
        return true;
    }
    
    /* eof */
    
    } // namespace Zmq::PGMImpl
            .ai_family    = family,
            .ai_socktype    = SOCK_STREAM,        /* not really */
            .ai_protocol    = IPPROTO_TCP,        /* not really */
        }, *result, *ai;
    
        int e = getaddrinfo (hostname, NULL, &hints, &result);
        if (0 == e) {
    /* NB: getaddrinfo may return multiple addresses, the sorting order of the
     * list defined by RFC 3484 and /etc/gai.conf
     */
            for (ai = result; NULL != ai; ai = ai->ai_next)
            {
                if (!(AF_INET == ai->ai_family || AF_INET6 == ai->ai_family))
                    continue;
                if (NULL == ai->ai_addr || 0 == ai->ai_addrlen)
                    continue;
                na_len += sizeof (struct addrinfo) + ai->ai_addrlen;
            }
    
            na = static_cast<struct addrinfo*>(memAllocZero (na_len));
            char* p = (char*)na;    /* point to start of block */
    
            for (ai = result; NULL != ai; ai = ai->ai_next)
            {
                if (!(AF_INET == ai->ai_family || AF_INET6 == ai->ai_family))
                    continue;
                if (NULL == ai->ai_addr || 0 == ai->ai_addrlen)
                    continue;
                struct addrinfo* t = (struct addrinfo*)(p);
                p += sizeof (struct addrinfo);
                memcpy (p, ai->ai_addr, ai->ai_addrlen);
                t->ai_family    = ai->ai_family;
                t->ai_addrlen    = ai->ai_addrlen;
                t->ai_addr    = (struct sockaddr*)p;
                p += ai->ai_addrlen;
                t->ai_next    = (NULL == ai->ai_next) ? NULL : (struct addrinfo*)p;
            }
            freeaddrinfo (result);
            *res = na;
    #ifdef GETNODEADDR_DEBUG
            {
                char list[1024], s[INET6_ADDRSTRLEN];
                list[0] = 0;
                for (ai = na; NULL != ai; ai = ai->ai_next) {
                 ZmqPGM_TR("Discovering primary IPv6 network interface."));
    #ifdef GETNODEADDR_DEBUG
        if (NULL != error)
            ZmqPGM_LOG_DEBUG("pgm_getnodeaddr() failed: %s", (*error)->message.ndata());
    #endif
        return false;
    ipv6_found:
    
        na_len = sizeof (struct addrinfo) + sockaddrLen (ifa6->ifa_addr);
        na = static_cast<struct addrinfo*>(memAllocZero (na_len));
        na->ai_family    = AF_INET6;
        na->ai_addrlen    = sockaddrLen (ifa6->ifa_addr);
        na->ai_addr    = (struct sockaddr*)((char*)na + sizeof (struct addrinfo));
        memcpy (na->ai_addr, ifa6->ifa_addr, na->ai_addrlen);
        freeifaddrs (ifap);
        *res = na;
        return true;
    }
    
    void
    freenodeaddr (
        struct addrinfo*    res
        )
    {
        memFree (res);
    }
    
    /* pick a node address that supports mulitcast traffic iff more than one
      static void *valloc(size_t size) {
        if (ZuUnlikely(!size)) return nullptr;
        size += Align;
        unsigned i = cacheI(size);
        auto ptr = static_cast<uint8_t *>(alloc_(size, i));
        *ptr = i;
        return ptr + Align;
      }
      static void vfree(const void *ptr_) {
        if (ZuUnlikely(!ptr_)) return;
        auto ptr = reinterpret_cast<const uint8_t *>(ptr_) - Align;
        free_(ptr, *ptr);
      }
    
    private:
      static void *alloc_(size_t size, unsigned i) {
        if (!NCaches || ZuUnlikely(i >= NCaches)) { // jumbo
          void *ptr;
      retry:
          if (ZuLikely(ptr = Zm::alignedAlloc<Align>(size))) return ptr;
          if (ZmHeapFail()) goto retry;
    ../PROVENANCE.md:30:| `mem.c` | `ZmqPGMMem.cc` |
    ../PROVENANCE.md:85:| `include/impl/mem.h` | `ZmqPGMMem_.hh` |
    ../PROVENANCE.md:109:| `include/pgm/mem.h` | `ZmqPGMMem.hh` |
    ../src/ZmqPGMMessages_.hh:38:#ifdef ZmqPGM_DEBUG
    ../src/ZmqPGMIF.cc:319:#if defined(IF_DEBUG) && defined(ZmqPGM_DEBUG)
    ../src/ZmqPGMIF.cc:347:#if defined(IF_DEBUG) && defined(ZmqPGM_DEBUG)
    ../src/ZmqPGMEngine.cc:32:#include "ZmqPGMMem_.hh"
    ../src/ZmqPGMGetIfAddrs.cc:32:#ifdef HAVE_GETIFADDRS
    ../src/ZmqPGMGetIfAddrs.cc:1040:#if defined( HAVE_GETIFADDRS )
    ../src/ZmqPGMGetIfAddrs.cc:1103:#endif /* HAVE_GETIFADDRS */
    ../src/ZmqPGMGetIfAddrs.cc:1120:#if defined( HAVE_GETIFADDRS )
    ../src/ZmqPGMGetIfAddrs.cc:1130:#endif /* !HAVE_GETIFADDRS */
    ../src/ZmqPGMMem_.hh:22:#ifndef ZmqPGMMem__HH
    ../src/ZmqPGMMem_.hh:23:#define ZmqPGMMem__HH
    ../src/ZmqPGMMem_.hh:34:#endif /* ZmqPGMMem__HH */
    ../src/CMakeLists.txt:19:  ZmqPGMMem.cc
    ../src/CMakeLists.txt:47:check_include_file_cxx(alloca.h HAVE_ALLOCA_H)
    ../src/CMakeLists.txt:48:check_cxx_symbol_exists(getifaddrs ifaddrs.h HAVE_GETIFADDRS)
    ../src/CMakeLists.txt:55:foreach(feature IN ITEMS HAVE_ALLOCA_H HAVE_GETIFADDRS HAVE_GETNETENT STRERROR_R_CHAR_P)
    ../src/ZmqPGMMem.cc:5: * Run with PGM_DEBUG=gc-friendly to appease most memory profilers.
    ../src/ZmqPGMMem.cc:30:#include "ZmqPGMMem_.hh"
    ../src/ZmqPGMMem.cc:127:    const errno_t err = dupenvS (&env, &envlen, "PGM_DEBUG");
    ../src/ZmqPGMPacketBuf.hh:40:#include "ZmqPGMMem.hh"
    ../src/ZmqPGMMem.hh:22:#ifndef ZmqPGMMem_HH
    ../src/ZmqPGMMem.hh:23:#define ZmqPGMMem_HH
    ../src/ZmqPGMMem.hh:25:#ifdef HAVE_ALLOCA_H
    ../src/ZmqPGMMem.hh:67:#endif /* ZmqPGMMem_HH */
    ../src/ZmqPGMFramework_.hh:39:#include "ZmqPGMMem.hh"
    ../src/ZmqPGMReedSolomon.cc:417:#ifdef USE_MALLOC_MATRIX
    ../src/ZmqPGMReedSolomon.cc:456:#ifdef USE_MALLOC_MATRIX
    ../src/ZmqPGMReceiver.cc:275:#ifdef ZmqPGM_DEBUG
    ../../cmake/ZComponents.cmake:set(Z_COMPONENT_NAMES mq mq_pgm u m t e f i v fb pb grpc dbus db db_mem db_sl db_sl_inspect db_pq df df_db df_pq df_arrow
    ../../cmake/ZComponents.cmake:set(Z_LINUX_COMPONENTS mq mq_pgm dbus pkt pkt_afp pkt_xdp pkt_dpdk pkt_sf pkt_mlx utcp)
    ../../cmake/ZComponents.cmake:set(Z_PRIVATE_mq_pgm mq)
    ../../cmake/ZComponents.cmake:set(Z_EXPLICIT_ROLE_itest mq_pgm)
    ../../cmake/ZComponents.cmake:set(Z_EXPLICIT_ROLE_interop df_pq comp df_arrow mq_pgm)
    ../../cmake/ZComponents.cmake:set(Z_LINUX_ROLE_interop dbus tls fix grpc http ws rest mcp um v mq_pgm)
    ../../cmake/ZComponents.cmake:set(Z_LINUX_ROLE_itest dbus tls fix http tc um gtk dash mq_pgm)
    ../../cmake/ResolveBuild.cmake:  if(role MATCHES "^(itest|interop)$" AND "mq_pgm" IN_LIST modules)
    ZmqPGMPacketBuf.cc:61:/* zero_padded can be any value */
    ZmqPGMTxWindow.cc:547:            if (!odata_skb->zero_padded) {
    ZmqPGMTxWindow.cc:551:                odata_skb->zero_padded = 1;
    ZmqPGMPacketBuf.hh:107:    unsigned        zero_padded:1;
    ZmqPGMPacketBuf.hh:129:        zero_padded = 0;
    ZmqPGMPacketBuf.hh:174:        if (zero_padded) return;
    ZmqPGMPacketBuf.hh:177:        zero_padded = 1;
    ZmqPGMPacketBuf.hh:263:        skb->zero_padded = 1;
    ZmqPGMPacketBuf.hh:278:    buf->zero_padded = 0;
    ZmqPGMRxWindow.cc:1373:        if (!skb->zero_padded) {
    ZmqPGMRxWindow.cc:1375:            skb->zero_padded = 1;
    ✓ • 0ms

## Activity

    $ cd zmq_pgm/src; rg '\b(malloc|calloc|realloc|free)\s*\(' | head -45; sed -n '23,85p' ZmqPGMGetNodeAddr.cc; head -33 ZmqPGMGetNetByName.cc; sed -n '447,465p' ZmqPGMReedSolomon.cc; head -65 ZmqPGMFramework_.hh; rg -n 'IfAddrs\s*\{' -A12; rg -n 'template <|Align =' ../../zm/src/ZmVHeap.hh | head; tail -4 ../../arc/zmq/index.md; cat ../../arc/zmq/009*/index.md; head -25 ../../docs/z_stl_boost_folly_bde_rust.md
    ZmqPGMGetNetByName.cc:            free (netdb);
    ZmqPGMGetNetByName.cc:        free (netdb);
    ZmqPGMGetNetByName.cc:    free (netdb);
    ZmqPGMGetIfAddrs.cc:    struct IfAddrsStorage* ifa = calloc (nlifr, sizeof (struct IfAddrsStorage));
    ZmqPGMSecurity_.hh:    free (pValue);
    ZmqPGMMem.cc:        void* mem = malloc (n_bytes);
    ZmqPGMMem.cc:        void* mem = calloc (1, n_bytes);
    ZmqPGMMem.cc:        void* mem = calloc (n_blocks, block_bytes);
    ZmqPGMMem.cc:    return realloc (mem, n_bytes);
    ZmqPGMMem.cc:        free (mem);
     * Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
     */
    
    #include <errno.h>
    #ifndef _WIN32
    #ifdef _AIX
    #   define IP_MULTICAST
    #   define _USE_IRS
    #endif
    #    include <netdb.h>
    #endif
    #include "ZmqPGMI18n_.hh"
    #include "ZmqPGMFramework_.hh"
    
    namespace Zmq::PGMImpl {
    
    //#define GETNODEADDR_DEBUG
    
    
    /* globals */
    
    
    /* return node addresses, similar to getaddrinfo('..localmachine") on Win2003.
     *
     * returns TRUE on success, returns FALSE on failure.
     */
    
    bool
    getnodeaddr (
        const sa_family_t       family,
          /* requested address family, AF_INET, AF_INET6, or AF_UNSPEC */
        struct addrinfo** __restrict__ res,        /* return list of addresses */
        Error**      __restrict__ error
        )
    {
        struct addrinfo* na;
        size_t na_len = 0;
    
        if (!(AF_INET == family || AF_INET6 == family || AF_UNSPEC == family)) return false;
        if (!(NULL != res)) return false;
        ZmqPGM_LOG_DEBUG ("pgm_getnodeaddr (family:%s res:%p error:%p)",
            familyString (family), (const void*)res, (const void*)error);
    
        char hostname[NI_MAXHOST];
        struct hostent* he;
    
        if (0 != gethostname (hostname, sizeof (hostname))) {
            const int save_errno = ZmqPGM_GET_LAST_SOCK_ERROR();
            char errbuf[1024];
            setError (error,
                     ZmqPGM_ERROR_DOMAIN_IF,
                     errorFromSocketErrno (save_errno),
                     ZmqPGM_TR("Resolving hostname: %s"),
                     sockStrerrorS (errbuf, sizeof (errbuf), save_errno)
                    );
            return false;
        }
        hostname[NI_MAXHOST - 1] = '\0';
    #ifdef GETNODEADDR_DEBUG
        ZmqPGM_LOG_DEBUG("Hostname discovered as \"%s\"", hostname);
    #endif
    
        struct addrinfo hints = {
    /* vim:ts=8:sts=8:sw=4:noai:noexpandtab
     *
     * Portable implementation of getnetbyname, returns a network address
     * from a given name.  On Unix systems the mapping is managed by a
     * system service and may be sourced from a network service, cached
     * locally, or read directly from a local file.  On systems without
     * such a service or when IPv6 is required a local file is supported
     * with compatible parsing of the network-name mapping format.
     *
     * Copyright (c) 2010-2011 Miru Limited.
     *
     * This library is free software; you can redistribute it and/or
     * modify it under the terms of the GNU Lesser General Public
     * License as published by the Free Software Foundation; either
     * version 2.1 of the License, or (at your option) any later version.
     *
     * This library is distributed in the hope that it will be useful,
     * but WITHOUT ANY WARRANTY; without even the implied warranty of
     * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
     * Lesser General Public License for more details.
     *
     * You should have received a copy of the GNU Lesser General Public
     * License along with this library; if not, write to the Free Software
     * Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
     */
    
    #include <stdio.h>
    #include "ZmqPGMFramework_.hh"
    
    namespace Zmq::PGMImpl {
    
    //#define GETNETBYNAME_DEBUG
    
    
    /* 2: invert it
     */
        matinvVandermonde (V_kk, k);
    
    /* 3: multiply by V_{k,n}
     */
        matmul (V_kn, V_kk, GM.data() + (k * k), n - k, k, k);
    
    #ifdef USE_MALLOC_MATRIX
        memFree (V);
    #endif
    
    /* 4: set identity matrix for original data
     */
        for (uint_fast8_t i = 0; i < k; i++)
        {
            GM[ (i * k) + i ] = 1;
        }
    /* vim:ts=8:sts=4:sw=4:noai:noexpandtab
     *
     * Framework collection.
     *
     * Copyright (c) 2010 Miru Limited.
     *
     * This library is free software; you can redistribute it and/or
     * modify it under the terms of the GNU Lesser General Public
     * License as published by the Free Software Foundation; either
     * version 2.1 of the License, or (at your option) any later version.
     *
     * This library is distributed in the hope that it will be useful,
     * but WITHOUT ANY WARRANTY; without even the implied warranty of
     * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
     * Lesser General Public License for more details.
     *
     * You should have received a copy of the GNU Lesser General Public
     * License along with this library; if not, write to the Free Software
     * Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
     */
    
    #ifndef ZmqPGMFramework__HH
    #define ZmqPGMFramework__HH
    
    #include <zof/ZmAtomic.hh>
    #include <zof/ZmPlatform.hh>
    #include <zof/ZmPLock.hh>
    #include <zof/ZmRWLock.hh>
    #include <zof/ZmScratch.hh>
    #include <zof/ZmSpinLock.hh>
    
    #define ZmqPGMFramework_Inside
    
    #include <zof/ZuByteSwap.hh>
    #include <zof/ZuIntrin.hh>
    
    #include "ZmqPGMError.hh"
    #include "ZmqPGMGSI.hh"
    #include "ZmqPGMMem.hh"
    #include "ZmqPGMMsgVec.hh"
    #include "ZmqPGMPacket.hh"
    #include "ZmqPGMPacketBuf.hh"
    #include "ZmqPGMSocket.hh"
    #include "ZmqPGMTime.hh"
    #include "ZmqPGMTSI.hh"
    #include "ZmqPGMTypes.hh"
    
    #include "ZmqPGMChecksum_.hh"
    #include "ZmqPGMCPU_.hh"
    #include "ZmqPGMErrno_.hh"
    #include "ZmqPGMFixed_.hh"
    #include "ZmqPGMGalois_.hh"
    #include "ZmqPGMGetIfAddrs_.hh"
    #include "ZmqPGMGetNetByName_.hh"
    #include "ZmqPGMGetNodeAddr_.hh"
    #include "ZmqPGMHistogram_.hh"
    #include "ZmqPGMIndexToAddr_.hh"
    #include "ZmqPGMIndexToName_.hh"
    #include "ZmqPGMInetNetwork_.hh"
    #include "ZmqPGMIP_.hh"
    #include "ZmqPGMMD5_.hh"
    #include "ZmqPGMMessages_.hh"
    #include "ZmqPGMNameToIndex_.hh"
    #include "ZmqPGMProcessor_.hh"
    #include "ZmqPGMRateControl_.hh"
    29:template <
    33:  unsigned Align = 1,
    47:template <
    79:  template <unsigned I>
    133:template <
    137:  unsigned Align = 1,
    - [006 · Hub drain interval](006_drain_interval/index.md) · 2026-12-22
    - [007 · Hub cache-line alignment](007_hub_alignment/index.md) · 2026-12-22
    - [008 · OpenPGM source layout and licensing](008_openpgm_layout/index.md) · 2026-12-22
    - [009 · OpenPGM build configuration](009_pgm_build_config/index.md) · 2026-12-22
    # 009 · OpenPGM build configuration
    
    The [module build](../../../zmq_pgm/src/CMakeLists.txt) now passes successful
    checks for `alloca.h`, `getifaddrs`, `getnetent` and the GNU `strerror_r`
    signature directly to the compiler as private definitions. The port uses
    one macro for the `strerror_r` return type. Removed the configuration
    template, 35 guarded includes and unused build flags. The independent
    OpenPGM peer keeps its own configuration.
    # Z, STL, Boost, Folly, BDE/NTF and Rust equivalents
    
    See the [container verb Rosetta stone](rosetta.md) for Z and STL insertion,
    lookup, iteration and removal idioms.
    
    The Rust column prefers language and standard-library APIs, then Cargo crates.
    Links lead to canonical reference or crate documentation; `latest` follows releases.
    
    The tables compare facilities by purpose. **Partial** names the nearest facility
    or building blocks, which may need custom integration. **None** / **N/A** means
    no direct equivalent. Any links provide related language rules or alternatives.
    These entries do not imply matching wire formats, allocation, ownership or
    lifecycle guarantees. Scroll wide tables horizontally to compare columns.
    
    <!-- Nonbreaking header padding sets column minima on GitHub, which removes
         inline CSS. Keep the padding when editing table headings. -->
    
    ## Contents
    
    - [Zu - Framework underlying foundation](#zu---framework-underlying-foundation)
      - [Abbreviated forwarding and move operations](#abbreviated-forwarding-and-move-operations)
      - [Compile-time constants](#compile-time-constants)
      - [Abbreviated type transformations and normalizations](#abbreviated-type-transformations-and-normalizations)
      - [Qualifier and reference constraints](#qualifier-and-reference-constraints)
      - [Type identity and inheritance constraints](#type-identity-and-inheritance-constraints)
    ✓ • 0ms

## Activity

    $ tail -45 zmq_pgm/src/ZmqPGMGetIfAddrs_.hh; sed -n '129,160p' zm/src/ZmVHeap.hh; sed -n '117,166p' zmq_pgm/src/ZmqPGMGetNodeAddr.cc; rg -n 'alloca\b|HAVE_ALLOCA' zmq_pgm/src; cat build/mq/ZMakeTests/zmq_pgm-unit-tests.cmake | head -10; ls build/mq-provider/bin/*PGM*
    #    include <net/if.h>
    #else
    #    include <ws2tcpip.h>
    #endif
    
    namespace Zmq::PGMImpl { struct IfAddrs; }
    
    #include "ZmqPGMTypes.hh"
    #include "ZmqPGMError.hh"
    
    namespace Zmq::PGMImpl {
    
    #ifndef IF_NAMESIZE
    #    ifdef IFNAMSIZ
    #        define IF_NAMESIZE    IFNAMSIZ
    #    elif defined(MAX_INTERFACE_NAME_LEN)
    #        define IF_NAMESIZE    MAX_INTERFACE_NAME_LEN
    #    elif defined(_WIN32)
    /* 40 for UUID, 256 for device path */
    #        define IF_NAMESIZE    256
    #    else
    #        define IF_NAMESIZE    16
    #    endif
    #endif
    
    struct IfAddrs
    {
        struct IfAddrs        *ifa_next;    /* Pointer to the next structure.  */
    
        char            *ifa_name;    /* Name of this network interface.  */
        unsigned int        ifa_flags;    /* Flags as from SIOCGIFFLAGS ioctl.  */
    
    #ifdef ifa_addr
    #    undef ifa_addr
    #endif
        struct sockaddr        *ifa_addr;    /* Network address of this interface.  */
        struct sockaddr        *ifa_netmask;    /* Netmask of this interface.  */
    };
    
    bool getIfAddrs (struct IfAddrs**__restrict__, Error**__restrict__);
    void freeifaddrs (struct IfAddrs*);
    
    } // namespace Zmq::PGMImpl
    
    #endif /* ZmqPGMGetIfAddrs__HH */
          });
        }
      }
    };
    template <
      ZuString ID,
      unsigned Min = ZmVHeap_DefltMin,
      unsigned Max = ZmVHeap_DefltMax,
      unsigned Align = 1,
      bool Sharded = false>
    using ZmVHeap = ZmVHeap_<ZuStringT<ID>, Min, Max, Align, Sharded>;
    
    #endif /* ZmVHeap_HH */
                memcpy (p, ai->ai_addr, ai->ai_addrlen);
                t->ai_family    = ai->ai_family;
                t->ai_addrlen    = ai->ai_addrlen;
                t->ai_addr    = (struct sockaddr*)p;
                p += ai->ai_addrlen;
                t->ai_next    = (NULL == ai->ai_next) ? NULL : (struct addrinfo*)p;
            }
            freeaddrinfo (result);
            *res = na;
    #ifdef GETNODEADDR_DEBUG
            {
                char list[1024], s[INET6_ADDRSTRLEN];
                list[0] = 0;
                for (ai = na; NULL != ai; ai = ai->ai_next) {
                    if (0 == sockaddrNtop (ai->ai_addr, s, sizeof (s))) {
                        if (ai != na) strcat (list, ", ");
                        strcat (list, s);
                    }
                }
                ZmqPGM_LOG_DEBUG("Hostname resolved as %s", list);
            }
    #endif
            return true;
        } else if (EAI_NONAME != e) {
            char errbuf[1024];
            setError (error,
                     ZmqPGM_ERROR_DOMAIN_IF,
                     errorFromEaiErrno (e, errno),
                     ZmqPGM_TR("Resolving hostname address: %s"),
                     gaiStrerrorS (errbuf, sizeof (errbuf), e));
    #ifdef GETNODEADDR_DEBUG
            if (NULL != error)
                ZmqPGM_LOG_DEBUG("pgm_getnodeaddr() failed: %s",
                  (*error)->message.ndata());
    #endif
            return false;
        } else if (AF_UNSPEC == family) {
            setError (error,
                     ZmqPGM_ERROR_DOMAIN_IF,
                     ZmqPGM_ERROR_NONAME,
                     ZmqPGM_TR("Resolving hostname address family."));
    #ifdef GETNODEADDR_DEBUG
            if (NULL != error)
                ZmqPGM_LOG_DEBUG("pgm_getnodeaddr() failed: %s",
                  (*error)->message.ndata());
    #endif
            return false;
        }
    
    /* Common case a dual stack host has incorrect IPv6 configuration, i.e.
    zmq_pgm/src/ZmqPGMMem.hh:25:#ifdef HAVE_ALLOCA_H
    zmq_pgm/src/ZmqPGMMem.hh:26:#    include <alloca.h>
    zmq_pgm/src/CMakeLists.txt:47:check_include_file_cxx(alloca.h HAVE_ALLOCA_H)
    zmq_pgm/src/CMakeLists.txt:55:foreach(feature IN ITEMS HAVE_ALLOCA_H HAVE_GETIFADDRS HAVE_GETNETENT STRERROR_R_CHAR_P)
    zmq_pgm/src/ZmqPGMGetIfAddrs.cc:148:    lifc.lifc_buf    = alloca (lifc.lifc_len);
    zmq_pgm/src/ZmqPGMGetIfAddrs.cc:187:    lifc6.lifc_buf     = alloca (lifc6.lifc_len);
    set(source_root [==[/home/ubuntu/src/z]==])
    set(binary_dir [==[/home/ubuntu/src/z/build/mq/bin]==])
    set(node [==[/usr/bin/node]==])
    set(runner [==[/home/ubuntu/src/z/deps/pnpm/zverify/pnpm-274853ba902d433fd557/node_modules/zprove/bin/zprove.js]==])
    set(asan [==[]==])
    list(APPEND emitters [==[/home/ubuntu/src/z/build/mq/ZTestPrograms/zmq_pgm-unit-tests/ZmqPGMTest]==])
    list(APPEND test_path [==[/home/ubuntu/.local/share/pnpm/bin]==])
    list(APPEND test_path [==[/home/ubuntu/.local/share/pnpm]==])
    list(APPEND test_path [==[/home/ubuntu/.local/bin]==])
    list(APPEND test_path [==[/home/ubuntu/src/z/deps/bin]==])
    build/mq-provider/bin/ZmqPGMTest
    ✓ • 0ms

## Assistant

CMake limits `mq_pgm` to Linux. I’ll use the native Linux interface APIs, remove the obsolete platform branches that depend on the wrappers, and move the address lists to named Z heaps. The independent OpenPGM peer will stay unchanged.

## Activity

    $ rg -n 'slots\[|skb =' zmq_pgm/src/ZmqPGM{Rx,Tx}Window.cc | grep -E ':(11[6-9][0-9]|2[89][0-9]|30[0-9]|31[0-9]):'; cat zmq_pgm/src/ZmqPGMGetNodeAddr.cc | sed -n '165,204p'; rg 'Z_TEST_MODULES|Z_COMPONENTS' build/mq-provider/CMakeCache.txt; cat zmq_pgm/src/CMakeLists.txt | tail -27; head -10 arc/index.md; rg -n 'ZmqPGMMem|PGM_DEBUG' zmq_pgm/test
    zmq_pgm/src/ZmqPGMTxWindow.cc:288:    skb = peek_slot(trail());
    zmq_pgm/src/ZmqPGMTxWindow.cc:311:        slots[index_].packet = NULL;
    zmq_pgm/src/ZmqPGMRxWindow.cc:306:        const struct PacketBuf* const first_skb = peek_slot(tg_sequence(skb->sequence));
    zmq_pgm/src/ZmqPGMRxWindow.cc:1181:    skb = peek_slot(trail_sequence);
    zmq_pgm/src/ZmqPGMRxWindow.cc:1188:        slots[index_].packet = NULL;
    
    /* Common case a dual stack host has incorrect IPv6 configuration, i.e.
     * hostname is only IPv4 and despite one or more IPv6 addresses.  Workaround
     * for this case is to resolve the IPv4 hostname, find the matching interface
     * and from that interface find an active IPv6 address taking global scope as
     * preference over link scoped addresses.
     */
        he = gethostbyname (hostname);
        if (NULL == he) {
            setError (error,
                     ZmqPGM_ERROR_DOMAIN_IF,
                     errorFromHErrno (h_errno),
    #ifndef _WIN32
                     ZmqPGM_TR("Resolving IPv4 hostname address: %s"),
                     hstrerror (h_errno)
    #else
                     ZmqPGM_TR("Resolving IPv4 hostname address: %s"),
                     wsastrerror (WSAGetLastError())
    #endif
                    );
    #ifdef GETNODEADDR_DEBUG
            if (NULL != error)
                ZmqPGM_LOG_DEBUG("pgm_getnodeaddr() failed: %s",
                  (*error)->message.ndata());
    #endif
            return false;
        }
    
        struct IfAddrs *ifap, *ifa, *ifa6;
        if (!getIfAddrs (&ifap, error)) {
            prefixError (error,
                     ZmqPGM_TR("Enumerating network interfaces: "));
    #ifdef GETNODEADDR_DEBUG
            if (NULL != error)
                ZmqPGM_LOG_DEBUG("pgm_getnodeaddr() failed: %s",
                  (*error)->message.ndata());
    #endif
            return false;
        }
    
    Z_COMPONENTS:STRING=mq_pgm;utcp;pkt_afp
    Z_TEST_MODULES:STRING=
      ZmqPGMTxWindow.cc
      ZmqPGMVersion.cc
      ZmqPGMWsaError.cc)
    z_target_build_options(ZmqPGM)
    target_link_libraries(ZmqPGM PRIVATE Z::mq)
    
    include(CheckIncludeFileCXX)
    include(CheckCXXSymbolExists)
    include(CheckCXXSourceCompiles)
    check_include_file_cxx(alloca.h HAVE_ALLOCA_H)
    check_cxx_symbol_exists(getifaddrs ifaddrs.h HAVE_GETIFADDRS)
    check_cxx_symbol_exists(getnetent netdb.h HAVE_GETNETENT)
    check_cxx_source_compiles("#include <string.h>
    int main() { char buf[80]; char *msg = strerror_r(0, buf, sizeof(buf)); return !msg; }"
      STRERROR_R_CHAR_P)
    
    target_compile_definitions(ZmqPGM PRIVATE USE_GALOIS_MUL_LUT)
    foreach(feature IN ITEMS HAVE_ALLOCA_H HAVE_GETIFADDRS HAVE_GETNETENT STRERROR_R_CHAR_P)
      if(${feature})
        target_compile_definitions(ZmqPGM PRIVATE ${feature})
      endif()
    endforeach()
    
    set_target_properties(ZmqPGM PROPERTIES INSTALL_RPATH "$ORIGIN")
    install(TARGETS ZmqPGM LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}" COMPONENT mq_pgm)
    install(FILES ../COPYING ../LICENSE ../README.md ../PROVENANCE.md
      DESTINATION "${CMAKE_INSTALL_DATADIR}/licenses/zmq_pgm" COMPONENT mq_pgm)
    # Z work archive
    
    Each module index lists numbered iterations. Dates mark the earliest evidence of work or its addition to the archive. Iteration indexes summarize the work and link to supporting artifacts. The build and repository sections cover work shared across modules.
    
    - [arc](arc/index.md)
    - [build](build/index.md)
    - [repository](repository/index.md)
    - [skills](skills/index.md)
    - [zdf_arrow](zdf_arrow/index.md)
    - [zcomp](zcomp/index.md)
    ✗ (1) • 0ms

## User

`GetNetByName`? shouldn't that use `ZiResolver`?

## Assistant

I’ll check whether `ZiResolver` supports network names and how the PGM parser uses them before changing that lookup.

## Activity

    $ rg -n 'getnetbyname|NetEntry|PGM_NETDB' zmq_pgm/src/ZmqPGM{IF,GetNetByName}.cc; rg -n 'class ZiResolver|resolve\(|lookup\(|getnetbyname|netent|/etc/networks' zi/src/*Resolver*; head -100 zi/src/ZiResolver.hh; ls zi/{,docs/}GUIDELINES.md; rg -n 'getnetbyname|/etc/networks' zi/src
    zmq_pgm/src/ZmqPGMGetNetByName.cc:3: * Portable implementation of getnetbyname, returns a network address
    zmq_pgm/src/ZmqPGMGetNetByName.cc:47:static struct NetEntry net;
    zmq_pgm/src/ZmqPGMGetNetByName.cc:50:static struct NetEntry *compatGetnetent (void);
    zmq_pgm/src/ZmqPGMGetNetByName.cc:52:static struct NetEntry* compatGetnetbyname (const char*);
    zmq_pgm/src/ZmqPGMGetNetByName.cc:65:        err = dupenvS (&netdb, &envlen, "PGM_NETDB");
    zmq_pgm/src/ZmqPGMGetNetByName.cc:117:struct NetEntry*
    zmq_pgm/src/ZmqPGMGetNetByName.cc:185:struct NetEntry*
    zmq_pgm/src/ZmqPGMGetNetByName.cc:190:    struct NetEntry *p;
    zmq_pgm/src/ZmqPGMGetNetByName.cc:211:struct NetEntry*
    zmq_pgm/src/ZmqPGMGetNetByName.cc:267: * ::getnetbyname(loopback)   = 0.0.0.127
    zmq_pgm/src/ZmqPGMGetNetByName.cc:268: * pgm_getnetbyname(loopback) = 127.0.0.0
    zmq_pgm/src/ZmqPGMGetNetByName.cc:276:struct NetEntry*
    zmq_pgm/src/ZmqPGMGetNetByName.cc:277:getnetbyname (
    zmq_pgm/src/ZmqPGMGetNetByName.cc:286:    err = dupenvS (&netdb, &envlen, "PGM_NETDB");
    zmq_pgm/src/ZmqPGMIF.cc:576:        const struct NetEntry* ne = getnetbyname (ifname);
    zmq_pgm/src/ZmqPGMIF.cc:1220:    const struct NetEntry* ne = getnetbyname (group);
    zi/src/ZiResolver.hh:201:  static ZmRef<Query> resolve(Host, ResolveFn);
    zi/src/ZiResolver.cc:118:class ZiResolver_Sched : public ZmHeap<ZiResolver_Sched>, public ZmScheduler {
    zi/src/ZiResolver.cc:298:ZmRef<Query> Main::resolve(Host host, ResolveFn fn)
    //  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
    //  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2
    
    // (c) Copyright 2026 Huw Rogers
    // This code is licensed by the MIT license (see LICENSE for details)
    
    // asynchronous DNS and host resolver
    
    #ifndef ZiResolver_HH
    #define ZiResolver_HH
    
    #ifndef ZiLib_HH
    #include <zof/ZiLib.hh>
    #endif
    
    #include <ares.h>
    
    #include <zof/ZuUnion.hh>
    
    #include <zof/ZmAssert.hh>
    #include <zof/ZmAtomic.hh>
    #include <zof/ZmEngine.hh>
    #include <zof/ZmGuard.hh>
    #include <zof/ZmPLock.hh>
    #include <zof/ZmHeap.hh>
    #include <zof/ZmFn.hh>
    #include <zof/ZmList.hh>
    #include <zof/ZmPolymorph.hh>
    #include <zof/ZmRef.hh>
    #include <zof/ZmScheduler.hh>
    
    #include <zof/ZtArray.hh>
    #include <zof/ZtBuiltin.hh>
    
    #include <zof/ZePlatform.hh>
    
    #include <zof/ZiEventLoop.hh>
    #include <zof/ZiIP.hh>
    
    namespace ZiResolver_ {
    
    struct Params {
      Params() = default;
      Params(const Params &) = default;
      Params &operator =(const Params &) = default;
      Params(Params &&) = default;
      Params &operator =(Params &&) = default;
    
      Params &&ipv4(bool b) { m_ipv4 = b; return ZuMv(*this); }
      Params &&ipv6(bool b) { m_ipv6 = b; return ZuMv(*this); }
      Params &&timeoutMS(unsigned v)
        { m_timeoutMS = v; return ZuMv(*this); }
      Params &&tries(unsigned v) { m_tries = v; return ZuMv(*this); }
      Params &&servers(ZuCSpan s) { m_servers = s; return ZuMv(*this); }
    
      ZmSchedParams &scheduler() { return m_scheduler; }
      const ZmSchedParams &scheduler() const { return m_scheduler; }
    
      template <typename L>
      Params &&scheduler(L &&l) {
        ZuFwd<L>(l)(m_scheduler);
        return ZuMv(*this);
      }
    
      bool ipv4() const { return m_ipv4; }
      bool ipv6() const { return m_ipv6; }
      unsigned timeoutMS() const { return m_timeoutMS; }
      unsigned tries() const { return m_tries; }
      const Zi::Name &servers() const { return m_servers; }
    
    private:
      ZmSchedParams    m_scheduler;
      Zi::Name    m_servers;
      bool        m_ipv4 = true;
      bool        m_ipv6 = true;
      unsigned    m_timeoutMS = 0;
      unsigned    m_tries = 0;
    };
    
    namespace DNSClass {
      enum {
        Internet = 1,
    #ifndef _WIN32
        IN = Internet
    #endif
      };
    }
    
    namespace DNSType {
      enum {
        A = 1,
        PTR = 12,
        MX = 15,
        TXT = 16,
        AAAA = 28,
        SRV = 33,
        CAA = 257,
        SVCB = 64,
        HTTPS = 65
      };
    ls: cannot access 'zi/GUIDELINES.md': No such file or directory
    ls: cannot access 'zi/docs/GUIDELINES.md': No such file or directory
    ✗ (1) • 0ms

## Activity

    $ rg -n 'getaddrinfo|[gG]etnetbyname|[gG]etnodeaddr|if_nametoindex' zmq_pgm/src/ZmqPGMIF.cc; sed -n '563,590p;1209,1238p' zmq_pgm/src/ZmqPGMIF.cc; sed -n '207,241p' zmq_pgm/src/ZmqPGMGetNetByName.cc; git status --short | tail -6
    378: * We could use if_nametoindex() but we might as well check that the interface is
    505:        const int eai = getaddrinfo (ifname, NULL, &hints, &res);
    576:        const struct NetEntry* ne = getnetbyname (ifname);
    690:        const int eai = getaddrinfo (ifname, NULL, &hints, &result);
    693:/* NB: getaddrinfo may return multiple addresses, one per interface & family.
    716:                ZmqPGM_LOG_DEBUG ("getaddrinfo() returned %d addresses.",
    769:                ZmqPGM_LOG_DEBUG ("getaddrinfo() returned 1 address.");
    1220:    const struct NetEntry* ne = getnetbyname (group);
    1349:    const int eai = getaddrinfo (group, NULL, &hints, &result);
    1363:/* NB: getaddrinfo may return multiple addresses, one per interface & family, only the first
    2147:          ("pgm_getaddrinfo (network:%s%s%s hints: {family:%s} res:%p error:%p)",
    2153:        ZmqPGM_LOG_DEBUG ("pgm_getaddrinfo (network:%s%s%s hints:%p res:%p error:%p)",
                      (*error)->message.ndata());
                return false;
            }
        }
    
    /* Network name into network address, can be expensive with NSS network lookup.
     * Limitation as per the man page NETWORKS(5):
     *
     * Only Class A, B or C networks are supported, partitioned networks
     * (i.e. network/26 or network/28) are not supported by this facility.
     */
        if (!(check_inet_network || check_inet6_network))
        {
            const struct NetEntry* ne = getnetbyname (ifname);
    /* ne::n_net in host byte order */
    
            if (ne) {
                switch (ne->n_net.ss_family) {
                case AF_INET: {
                    struct sockaddr_in sa;
                    if (AF_INET6 == family) {
                        setError (error,
                                 ZmqPGM_ERROR_DOMAIN_IF,
                                 ZmqPGM_ERROR_NODEV,
                                 ZmqPGM_TR("IP address family conflict when "
                                   "resolving network name %s%s%s, found "
                                   "AF_INET when AF_INET6 expected."),
                                 ifname ? "\"" : "", ifname ? ifname :
            {
                char multicast_group[1024];
                if (0 != sockaddrNtop (addr, multicast_group, sizeof (multicast_group)))
                    multicast_group[0] = 0;
                ZmqPGM_LOG_DEBUG ("parse_group() evaluated as \"%s\".", multicast_group);
            }
    #endif
            return true;
        }
    
    /* NSS network */
        const struct NetEntry* ne = getnetbyname (group);
    /* ne::n_net in host byte order */
        if (ne) {
            switch (ne->n_net.ss_family) {
            case AF_INET: {
                struct sockaddr_in sa;
                if (AF_INET6 == family) {
                    setError (error,
                             ZmqPGM_ERROR_DOMAIN_IF,
                             ZmqPGM_ERROR_NODEV,
                             ZmqPGM_TR("IP address family conflict when "
                               "resolving network name %s%s%s, found IPv4 when "
                               "IPv6 expected."),
                             group ? "\"" : "", group ? group : "(null)", group ?
                               "\"" : "");
                    if (NULL != error)
                        ZmqPGM_LOG_DEBUG ("parse_group() failed: %s",
                          (*error)->message.ndata());
                    return false;
    }
    
    #ifdef HAVE_GETNETENT
    static
    struct NetEntry*
    nativeGetnetbyname (
        const char*    name
        )
    {
        struct sockaddr_in sa;
        struct in_addr addr;
        struct netent *ne;
        char **cp, **q, **r;
        size_t len;
    
        if (NULL == name)
            return NULL;
    
        setnetent (0);
        while (NULL != (ne = getnetent())) {
            if (!strncmp (ne->n_name, name, BUFSIZ))
                goto found;
            for (cp = ne->n_aliases; *cp != 0; cp++)
                if (!strncmp (*cp, name, BUFSIZ))
                    goto found;
        }
        endnetent();
        return NULL;
    found:
    /* copy result into own global static buffer */
        len = strlen (ne->n_name) + 1;
        if (len > BUFSIZ)
            return NULL;
        memcpy (line, ne->n_name, len);
            net.n_name = line;
     M zmq_pgm/src/ZmqPGMTSI.cc
     M zmq_pgm/src/ZmqPGMTimer.cc
     M zmq_pgm/src/ZmqPGMTxWindow.cc
     M zmq_pgm/src/ZmqPGMVersion.cc
     M zmq_pgm/src/ZmqPGMWsaError.cc
    ?? arc/zmq/009_pgm_build_config/
    ✓ • 0ms

## Assistant

`ZiResolver` handles asynchronous DNS and host lookups. `GetNetByName` looks up network aliases through NSS or `PGM_NETDB`, which `ZiResolver` doesn’t support. The separate hostname lookups in `ZmqPGMIF.cc` are candidates for `ZiResolver`. I’ll preserve network alias handling and remove its temporary string allocations.

## User

use the same facilities `zpkt` uses for this

## User

or `zquic`

## Activity

    $ ls {zpkt,zquic}/{,docs/}GUIDELINES.md; rg -n 'ZiResolver|if_nametoindex|getifaddrs|getnetbyname|getaddrinfo|ZiIf|ZiInterface|ZiNet|ZiIP::resolve' zpkt/src zquic/src | head -60; rg -n 'interface|address|resolv' zpkt/GUIDELINES.md zquic/GUIDELINES.md | head -35; ls zi/src | grep -Ei 'iface|interface|addr|net|^ZiI'
    zpkt/GUIDELINES.md
    zquic/GUIDELINES.md
    ls: cannot access 'zpkt/docs/GUIDELINES.md': No such file or directory
    ls: cannot access 'zquic/docs/GUIDELINES.md': No such file or directory
    zpkt/src/ZpktNif.cc:181:  auto index = if_nametoindex(text);
    zpkt/src/ZpktIngress.cc:114:  return if_nametoindex(device) == ifindex ? 0 : ENODEV;
    zquic/GUIDELINES.md:16:  address types, and module-local helpers before adding ad hoc string or STL
    zquic/GUIDELINES.md:46:  Its `RxPkt` metadata holds peer/local addresses and ECN on that same object;
    zquic/GUIDELINES.md:61:node with destination address and ECN metadata. Rx and retained plaintext buffers
    zquic/GUIDELINES.md:150:Preferred-server-address migration starts after client handshake confirmation.
    zquic/GUIDELINES.md:151:Keep the original endpoint active while probing the advertised address with
    zquic/GUIDELINES.md:158:never use the primary diagnostic address to infer a packet's destination. Retain
    zquic/GUIDELINES.md:166:The 2026-11-22 QIR image passed preferred-address migration with ngtcp2 in
    zquic/GUIDELINES.md:172:Server candidate identity includes local and remote addresses and the binding's
    zquic/GUIDELINES.md:181:server and concurrent connections in both address families.
    zquic/GUIDELINES.md:363:fixed-size scalar data, IP address/port data, protocol IDs, error codes,
    zquic/GUIDELINES.md:384:types. `ZiIP` already knows how to print itself, and qlog endpoint/address
    zquic/GUIDELINES.md:386:`ZiSockAddr`, ports, and enum/scalar fields. Do not add qlog-local IP address
    zpkt/GUIDELINES.md:4:[interface contract](INTERFACE.md). The contract supersedes earlier plans.
    zpkt/GUIDELINES.md:7:  loads a configured plugin and its owned typed interface map. DPDK Plugin owns
    zpkt/GUIDELINES.md:61:  nonzero `txSid` in the named interface Cf. `env->nif(mx, name)` validates that
    zpkt/GUIDELINES.md:125:* Claim the named interface's entire ingress during open. Keep the socket-owned
    ZiIOBuf.hh
    ZiIOContext.hh
    ZiIP.cc
    ZiIP.hh
    ✓ • 0ms

## Activity

    $ head -22 zpkt/GUIDELINES.md; head -20 zquic/GUIDELINES.md; sed -n '142,207p' zpkt/src/ZpktNif.cc; rg -n 'ZiResolver|ZiIP\{|ZiIP\(|\.resolve\(' zquic/{src,test,example} zpkt/src | head -35; rg -n 'network|ifindex|ifIdx|addrInfo|AddrInfo|group|ZiIP' zmq_pgm/src/ZmqPGM.cc | head -64; rg -n 'getnodeaddr\s*\(|getIfAddrs\s*\(|ifNametoindex\s*\(|getAddrInfo\s*\(' zmq_pgm/src | head -50; rg -n 'resolve|scan\(|inet_pton' zi/src/ZiIP.{cc,hh} | head -36
    # Zpkt implementation rules
    
    Follow the repository guidance in ../AGENTS.md and the caller-supplied
    [interface contract](INTERFACE.md). The contract supersedes earlier plans.
    
    * Applications retain an intrusive `Env` before creating Nifs. `Env::init(cf)`
      loads a configured plugin and its owned typed interface map. DPDK Plugin owns
      EAL directly. Opening happens only in `Env::nif(mx, name)`, which returns an
      initialized, stopped, unallocated Nif. Claim a DPDK port through finalization;
      allocate the whole immutable pool set transactionally and retain it across runs.
    * Serialize Env setup and finalization. Env owns a unique name-keyed tree of
      Nif references; each child has a raw Env pointer. A same-name/multiplexer hit
      returns the existing Nif without querying or reopening, including while running.
      Env has no engine or start/stop API. Stop/drain children and return buffers
      before Env finalization; release external child references before Env destruction.
    * Core Nif query and shared rtnetlink transport belong in `src`. Keep
      AF_XDP sockets, UMEM, BPF attachment and pools in `xdp`, AF_PACKET sockets
      and pools in `afp`, and DPDK native resources, EAL and pools in `dpdk`.
      Build the loadable modules after common `libZpkt`.
    * Treat `_loop` as backend-provided loopback. Check capability before any
      host lookup. AF_XDP and AF_PACKET use the core-supplied host geometry.
      DPDK selects the configured port and takes geometry from ethdev.
    # zquic supplementary guidelines
    
    These guidelines are the audit checklist for code changes in `zquic`. They
    supplement the repo-wide rules in `../docs/guidelines.md`; follow both when editing
    or reviewing `zquic` code. Implementation discovery and source navigation live
    in `README.md`.
    
    # General zquic
    
    - Keep QUIC runtime work on the owning Rx or Tx thread. Do not add locks to
      make non-owner access convenient.
    - Keep protocol state changes close to the RFC mechanism they implement.
      Cross-thread entry points should snapshot only destination-owned metadata and
      immediately post to the owning thread.
    - Use existing `Zquic` protocol enums, fixed-size protocol values, Z socket
      address types, and module-local helpers before adding ad hoc string or STL
      representations.
    - Debug text logging is unrelated to qlog. Use `ZiLOG(Debug, ...)` for debug
      text and keep qlog instrumentation behind `ZquicLOG`.
    
          return fail(failed<"rtnetlink link operation">(error), error);
        }
        if (!reply) { if (owned) close(fd); return {}; }
          } else if (reply && header->nlmsg_type == RTM_NEWLINK) {
        reply->length(header->nlmsg_len);
        memcpy(reply->data(), header, header->nlmsg_len);
        if (owned) close(fd);
        return {};
          }
        }
        if (remaining) return fail(malformed(native));
      }
    }
    
    static ZuUnion<NifInfo, ZeException> query(unsigned ifindex)
    {
      struct {
        nlmsghdr header{};
        ifinfomsg info{};
      } request;
      request.header.nlmsg_len = NLMSG_LENGTH(sizeof(ifinfomsg));
      request.header.nlmsg_type = RTM_GETLINK;
      request.header.nlmsg_flags = NLM_F_REQUEST;
      request.header.nlmsg_seq = 1;
      request.info.ifi_family = AF_UNSPEC;
      request.info.ifi_index = ifindex;
      NifReply reply;
      auto result = nifTransact(request.header, &reply);
      if (result.is<ZeException>()) return ZuMv(result).p<ZeException>();
      return parseLink(reinterpret_cast<const nlmsghdr *>(reply.data()), nullptr);
    }
    
    ZuUnion<NifInfo, ZeException> nifQuery(ZuCSpan name)
    {
      if (!name || name.length() >= IF_NAMESIZE || memchr(name.data(), 0, name.length()))
        return ZeEXCEPT(Error, "Zpkt", "invalid packet interface name");
      char text[IF_NAMESIZE];
      memcpy(text, name.data(), name.length());
      text[name.length()] = 0;
      auto index = if_nametoindex(text);
      if (!index) {
        auto error = ZeLastError;
        return ZeEXCEPT(Error, "Zpkt", ([name = ZeString{name}, error](auto &out) {
          out << "resolve packet interface " << name << ": " << error;
        }));
      }
      return query(index);
    }
    
    } // namespace Zpkt
    zpkt/src/ZpktEnv.cc:43:  auto fn = reinterpret_cast<PluginFn>(module.resolve(ZpktPluginFnSym, &error));
    zquic/test/ZquicHandshakeTest.cc:382:    .ipv4 = ZiSockAddr{ZiIP{"127.0.0.1"}, 8443},
    zquic/test/ZquicHandshakeTest.cc:383:    .ipv6 = ZiSockAddr{ZiIP{"::1"}, 8443},
    zquic/test/ZquicLoopTest.cc:360:    ZiSockAddr{ZiIP("127.0.0.1"), 10000},
    zquic/test/ZquicLoopTest.cc:361:    ZiSockAddr{ZiIP("127.0.0.1"), 10001});
    zquic/test/ZquicLoopTest.cc:376:    ZiSockAddr{ZiIP("127.0.0.1"), 10002},
    zquic/test/ZquicLoopTest.cc:377:    ZiSockAddr{ZiIP("127.0.0.1"), 10003});
    zquic/test/ZquicLoopTest.cc:392:    ZiSockAddr{ZiIP("127.0.0.1"), 10004},
    zquic/test/ZquicLoopTest.cc:393:    ZiSockAddr{ZiIP("127.0.0.1"), 10005});
    zquic/test/ZquicLoopTest.cc:413:    ZiSockAddr{ZiIP("127.0.0.1"), 10006},
    zquic/test/ZquicLoopTest.cc:414:    ZiSockAddr{ZiIP("127.0.0.1"), 10007});
    zquic/test/ZquicLoopTest.cc:435:    ZiSockAddr{ZiIP("127.0.0.1"), 10008},
    zquic/test/ZquicLoopTest.cc:436:    ZiSockAddr{ZiIP("127.0.0.1"), 10009});
    zquic/test/ZquicLoopTest.cc:446:    ZiSockAddr{ZiIP("127.0.0.1"), 10010},
    zquic/test/ZquicLoopTest.cc:447:    ZiSockAddr{ZiIP("127.0.0.1"), 10011});
    zquic/test/ZquicAckPublishTest.cc:133:      "12345678", ZiSockAddr{ZiIP{"127.0.0.1"}, 443},
    zquic/test/ZquicAckPublishTest.cc:373:    link->beginAckRx(ZiSockAddr{ZiIP{"127.0.0.2"}, 443}, {}, false);
    zquic/test/ZquicCodecTest.cc:792:  p.ipv4 = {ZiIP{"192.0.2.1"}, 4433};
    zquic/test/ZquicCodecTest.cc:793:  p.ipv6 = {ZiIP{"2001:db8::1"}, 4434};
    zquic/test/ZquicCodecTest.cc:806:  ZuCHECK(p.select(ZiIP{"192.0.2.2"}) == p.ipv4 &&
    zquic/test/ZquicCodecTest.cc:807:      p.select(ZiIP{"2001:db8::2"}) == p.ipv6,
    zquic/test/ZquicCodecTest.cc:832:      q.ipv6 == p.ipv6 && !q.select(ZiIP{"192.0.2.2"}),
    zquic/test/ZquicCodecTest.cc:922:  ZiSockAddr addr{ZiIP("127.0.0.1"), 12345};
    zquic/test/ZquicCodecTest.cc:923:  ZiSockAddr other{ZiIP("127.0.0.2"), 12345};
    zquic/test/ZquicCodecTest.cc:924:  ZiSockAddr otherPort{ZiIP("127.0.0.1"), 12346};
    zquic/test/ZquicAPITest.cc:1188:  ZiSockAddr localAddr{ZiIP{localIP}, 4433};
    zquic/test/ZquicAPITest.cc:1189:  ZiSockAddr remoteAddr{ZiIP{remoteIP}, 50000};
    zquic/test/ZquicAPITest.cc:1237:  ZiSockAddr promotedRemote{ZiIP{remoteIP}, 50001};
    zquic/test/ZquicAPITest.cc:1988:  ZiSockAddr localAddr{ZiIP{localIP}, 4433};
    zquic/test/ZquicAPITest.cc:1989:  ZiSockAddr oldRemote{ZiIP{oldRemoteIP}, 50000};
    zquic/test/ZquicAPITest.cc:1991:  ZiSockAddr newRemote{ZiIP{oldRemoteIP}, 50001};
    zquic/test/ZquicAPITest.cc:1992:  ZiSockAddr failRemote{ZiIP{oldRemoteIP}, 50002};
    zquic/test/ZquicAPITest.cc:1993:  ZiSockAddr disabledRemote{ZiIP{oldRemoteIP}, 50003};
    zquic/test/ZquicAPITest.cc:2305:  ZiSockAddr localAddr{ZiIP{"127.0.0.1"}, 4433};
    zquic/test/ZquicAPITest.cc:2306:  ZiSockAddr oldRemote{ZiIP{"127.0.0.1"}, 50000};
    20:  Network    network;
    29:  (network, (Required),        String),
    51:  if (m_addr) PGMImpl::freeAddrInfo(m_addr);
    67:  if (!cf.network || cf.port <= 0 || cf.port > 65535 ||
    90:  if (!PGMImpl::getAddrInfo(cf.network, nullptr, &m_addr, nullptr) ||
    93:  auto &group = m_addr->sendGroups[0];
    94:  auto socket = m_socket = PGMImpl::Socket::create(group.gsr_group.ss_family);
    115:  iface.ir_interface = group.gsr_interface;
    116:  iface.ir_address = group.gsr_addr;
    120:      !socket->configureGroups(group, m_addr->recvGroups[0]))
    141:  if (!m_socket->connect_group(nullptr)) return false;
    zmq_pgm/src/ZmqPGMGetIfAddrs_.hh:72:bool getIfAddrs (struct IfAddrs**__restrict__, Error**__restrict__);
    zmq_pgm/src/ZmqPGMSocket.hh:84:bool getAddrInfo (const char*__restrict__, const struct AddrInfo*const __restrict__,
    zmq_pgm/src/ZmqPGMIndexToAddr.cc:72:    if (!getIfAddrs (&ifap, error)) {
    zmq_pgm/src/ZmqPGMIndexToAddr.cc:84:        const unsigned i = ifNametoindex (iffamily, ifa->ifa_name);
    zmq_pgm/src/ZmqPGMGetNodeAddr_.hh:40: bool getnodeaddr (const sa_family_t, struct addrinfo**__restrict__, Error**__restrict__);
    zmq_pgm/src/ZmqPGMNameToIndex.cc:239:ifNametoindex (
    zmq_pgm/src/ZmqPGMGetIfAddrs.cc:1110:getIfAddrs (
    zmq_pgm/src/ZmqPGMIF.cc:222:    if (!getIfAddrs (&ifap, NULL))
    zmq_pgm/src/ZmqPGMIF.cc:239:          ifNametoindex (ifa->ifa_addr->sa_family, ifa->ifa_name);
    zmq_pgm/src/ZmqPGMIF.cc:274:    if (getAddrInfo ("", NULL, &res, NULL))
    zmq_pgm/src/ZmqPGMIF.cc:858:    if (!getIfAddrs (&ifap, error)) {
    zmq_pgm/src/ZmqPGMIF.cc:890:        const unsigned ifindex = ifNametoindex (ifa->ifa_addr->sa_family, ifa->ifa_name);
    zmq_pgm/src/ZmqPGMIF.cc:2129:getAddrInfo (
    zmq_pgm/src/ZmqPGMNameToIndex_.hh:37: unsigned ifNametoindex (const sa_family_t, const char*);
    zmq_pgm/src/ZmqPGM.cc:90:  if (!PGMImpl::getAddrInfo(cf.network, nullptr, &m_addr, nullptr) ||
    zmq_pgm/src/ZmqPGMGetNodeAddr.cc:51:getnodeaddr (
    zmq_pgm/src/ZmqPGMGetNodeAddr.cc:63:    ZmqPGM_LOG_DEBUG ("pgm_getnodeaddr (family:%s res:%p error:%p)",
    zmq_pgm/src/ZmqPGMGetNodeAddr.cc:149:            ZmqPGM_LOG_DEBUG("pgm_getnodeaddr() failed: %s",
    zmq_pgm/src/ZmqPGMGetNodeAddr.cc:160:            ZmqPGM_LOG_DEBUG("pgm_getnodeaddr() failed: %s",
    zmq_pgm/src/ZmqPGMGetNodeAddr.cc:187:            ZmqPGM_LOG_DEBUG("pgm_getnodeaddr() failed: %s",
    zmq_pgm/src/ZmqPGMGetNodeAddr.cc:194:    if (!getIfAddrs (&ifap, error)) {
    zmq_pgm/src/ZmqPGMGetNodeAddr.cc:199:            ZmqPGM_LOG_DEBUG("pgm_getnodeaddr() failed: %s",
    zmq_pgm/src/ZmqPGMGetNodeAddr.cc:224:        ZmqPGM_LOG_DEBUG("pgm_getnodeaddr() failed: %s", (*error)->message.ndata());
    zmq_pgm/src/ZmqPGMGetNodeAddr.cc:246:        ZmqPGM_LOG_DEBUG("pgm_getnodeaddr() failed: %s", (*error)->message.ndata());
    zmq_pgm/src/ZmqPGMGetNodeAddr.cc:286:    if (!getnodeaddr (family, &result, error)) {
    zmq_pgm/src/ZmqPGMGetNodeAddr.cc:298:    if (!getIfAddrs (&ifap, error)) {
    zi/src/ZiIP.hh:82:    if (resolve(ZuFwd<S>(s), &e) != Zi::OK) throw e;
    zi/src/ZiIP.hh:98:    if (resolve(ZuFwd<S>(s), &e) != Zi::OK) throw e;
    zi/src/ZiIP.hh:267:  int resolve(S &&s, ZeError *e = 0) {
    zi/src/ZiIP.hh:270:    return resolve_(ZuMv(host), e);
    zi/src/ZiIP.hh:276:  ZiAPI int resolve_(Zi::Hostname host, ZeError *e);
    zi/src/ZiIP.cc:137:int ZiIP::resolve_(Zi::Hostname host, ZeError *e)
    zi/src/ZiIP.cc:148:  // ZmBlock waits for the resolver completion while the result storage is live.
    zi/src/ZiIP.cc:151:    ZiResolver::resolve(ZuMv(host),
    zi/src/ZiIP.cc:175:  // ZmBlock waits for the resolver completion while the result storage is live.
    ✓ • 0ms

## Activity

    $ rg -n 'network|239\.|ff[0-9]' zmq_pgm/{test,itest} -g'*.cc' | head -30; cat zmq_pgm/src/ZmqPGMSocket.hh | sed -n '35,102p'; rg -n 'getnodeaddr|getmulticast|[iI]fIndex|ifIndextoaddr|ifIndextoname|[iI]netNetwork|getAddrInfo|freeAddrInfo|groupSourceReq|gsr_addr' zmq_pgm/src --glob '!ZmqPGMIF.cc' | head -70; sed -n '125,175p' zi/src/ZiIP.cc; rg -n '^\w+ \(' zmq_pgm/src/ZmqPGMIF.cc | head -60; sed -n '480,546p;668,719p;1326,1370p' zmq_pgm/src/ZmqPGMIF.cc
    zmq_pgm/itest/zmqpgmitest.cc:116:  bool start(const char *network) {
    zmq_pgm/itest/zmqpgmitest.cc:131:    const char *args[] = {launcher, "--peer", program, network,
    zmq_pgm/itest/zmqpgmitest.cc:202:static const char *network()
    zmq_pgm/itest/zmqpgmitest.cc:205:  return value ? value : ";239.192.42.2";
    zmq_pgm/itest/zmqpgmitest.cc:211:  return value ? value : network();
    zmq_pgm/itest/zmqpgmitest.cc:217:  text << "network: \"" << network() << "\", port: 21200, udp: " <<
    zmq_pgm/itest/zmqpgmitest.cc:228:  ZuCheck(!peer.start("192.0.2.250;239.192.42.2"));
    zmq_pgm/test/ZmqPGMTest.cc:41:  auto network = getenv("ZMQ_NETWORK");
    zmq_pgm/test/ZmqPGMTest.cc:42:  return ZfCf::scan(ZtString<>{} << "network: \"" <<
    zmq_pgm/test/ZmqPGMTest.cc:43:    (network ? network : ";239.192.42.1") << "\", port: 21100, udp: 21101");
    zmq_pgm/test/ZmqPGMTest.cc:55:    "network: \";239.192.42.1\"",
    zmq_pgm/test/ZmqPGMTest.cc:56:    "network: \";239.192.42.1\", port: 0",
    zmq_pgm/test/ZmqPGMTest.cc:57:    "network: \";239.192.42.1\", port: 21100, fragment: invalid"
    #endif
    #include <zof/ZtArray.hh>
    #include <zof/ZtEnum.hh>
    
    #include "ZmqPGMTypes.hh"
    #include "ZmqPGMError.hh"
    #include "ZmqPGMMsgVec.hh"
    #include "ZmqPGMTSI.hh"
    
    namespace Zmq::PGMImpl {
    
    struct SockAddr {
        uint16_t                sa_port;    /* data-destination port */
        TSI                    sa_addr;
    };
    
    
    /* Extends RFC 3678 struct group_req, but not always binary compatible due to forced packing, e.g.
     * OSX. */
    struct GroupSourceReq
    {
        uint32_t        gsr_interface;    /* interface index */
        struct sockaddr_storage    gsr_group;    /* group address */
        struct sockaddr_storage    gsr_source;    /* group source */
        struct sockaddr_storage    gsr_addr;    /* interface address */
    };
    
    struct AddrInfo : ZmHeap<AddrInfo> {
        friend ZuStringT<"Zmq.PGM.AddrInfo"> ZmHeapID(AddrInfo*);
        sa_family_t    ai_family = {};
        using Groups = ZtArray<GroupSourceReq, ZtArrayHeapID<"Zmq.PGM.Group">>;
        Groups        recvGroups;
        Groups        sendGroups;
    };
    
    struct InterfaceReq {
        uint32_t                ir_interface;
        uint32_t                ir_scope_id;
        struct sockaddr_storage            ir_address;
    };
    
    #define    ZmqPGM_HAS_IR_ADDRESS    1
    
    ZtEnumNS(, IOStatus, uint8_t,
        Error, Normal, Reset, Fin, EndOfStream, WouldBlock, RateLimited, TimerPending,
          Congestion);
    
    /* Socket count for event handlers */
    
    bool getAddrInfo (const char*__restrict__, const struct AddrInfo*const __restrict__,
      struct AddrInfo**__restrict__, Error**__restrict__);
    void freeAddrInfo (struct AddrInfo*);
    
    #if defined( POLLIN ) && defined( POLLOUT )
    #endif
    #if defined( _WIN32 ) && ( _WIN32_WINNT >= 0x0600 )
    #endif
    #if defined( EPOLLIN ) && defined( EPOLLOUT )
    #endif
    
    static
    const char*
    familyString (
        const int       family
        )
    {
        const char* c;
    
    zmq_pgm/src/ZmqPGMGetNetByName.cc:149:    if (0 == inetNetwork (cp, &sin)) {
    zmq_pgm/src/ZmqPGMIndexToAddr_.hh:38: bool ifIndextoaddr (const unsigned, const sa_family_t, const uint32_t,
    zmq_pgm/src/ZmqPGMNameToIndex.cc:85:    DWORD dwRet, ifIndex;
    zmq_pgm/src/ZmqPGMNameToIndex.cc:135:                ifIndex = pAdapter->Index;
    zmq_pgm/src/ZmqPGMNameToIndex.cc:137:                return ifIndex;
    zmq_pgm/src/ZmqPGMNameToIndex.cc:165:    ULONG ifIndex;
    zmq_pgm/src/ZmqPGMNameToIndex.cc:173:    dwRet = GetAdapterIndex ((LPWSTR)szAdapterName, &ifIndex);
    zmq_pgm/src/ZmqPGMNameToIndex.cc:175:        return ifIndex;
    zmq_pgm/src/ZmqPGMNameToIndex.cc:222:            ifIndex = AF_INET6 == iffamily ? adapter->Ipv6IfIndex : adapter->IfIndex;
    zmq_pgm/src/ZmqPGMNameToIndex.cc:224:            return ifIndex;
    zmq_pgm/src/ZmqPGMSocket.hh:59:    struct sockaddr_storage    gsr_addr;    /* interface address */
    zmq_pgm/src/ZmqPGMSocket.hh:84:bool getAddrInfo (const char*__restrict__, const struct AddrInfo*const __restrict__,
    zmq_pgm/src/ZmqPGMSocket.hh:86:void freeAddrInfo (struct AddrInfo*);
    zmq_pgm/src/ZmqPGMIndexToAddr.cc:42:ifIndextoaddr (
    zmq_pgm/src/ZmqPGM.cc:51:  if (m_addr) PGMImpl::freeAddrInfo(m_addr);
    zmq_pgm/src/ZmqPGM.cc:90:  if (!PGMImpl::getAddrInfo(cf.network, nullptr, &m_addr, nullptr) ||
    zmq_pgm/src/ZmqPGM.cc:116:  iface.ir_address = group.gsr_addr;
    zmq_pgm/src/ZmqPGMGetNodeAddr_.hh:40: bool getnodeaddr (const sa_family_t, struct addrinfo**__restrict__, Error**__restrict__);
    zmq_pgm/src/ZmqPGMIndexToName.cc:35:ifIndextoname (
    zmq_pgm/src/ZmqPGMIndexToName_.hh:34: char* ifIndextoname (unsigned, char*);
    zmq_pgm/src/ZmqPGMSocket.cc:357:    else if (!ifIndextoaddr(send_req->ir_interface, family, send_req->ir_scope_id,
    zmq_pgm/src/ZmqPGMInetNetwork.cc:75:inetNetwork (
    zmq_pgm/src/ZmqPGMGetIfAddrs.cc:813:                adapter->AdapterName, adapter->IfIndex, adapter->Ipv6IfIndex);
    zmq_pgm/src/ZmqPGMInetNetwork_.hh:22:#ifndef ZmqPGMInetNetwork__HH
    zmq_pgm/src/ZmqPGMInetNetwork_.hh:23:#define ZmqPGMInetNetwork__HH
    zmq_pgm/src/ZmqPGMInetNetwork_.hh:37: int inetNetwork (const char*__restrict__, struct in_addr*__restrict__);
    zmq_pgm/src/ZmqPGMInetNetwork_.hh:44:#endif /* ZmqPGMInetNetwork__HH */
    zmq_pgm/src/ZmqPGMGetNodeAddr.cc:51:getnodeaddr (
    zmq_pgm/src/ZmqPGMGetNodeAddr.cc:63:    ZmqPGM_LOG_DEBUG ("pgm_getnodeaddr (family:%s res:%p error:%p)",
    zmq_pgm/src/ZmqPGMGetNodeAddr.cc:149:            ZmqPGM_LOG_DEBUG("pgm_getnodeaddr() failed: %s",
    zmq_pgm/src/ZmqPGMGetNodeAddr.cc:160:            ZmqPGM_LOG_DEBUG("pgm_getnodeaddr() failed: %s",
    zmq_pgm/src/ZmqPGMGetNodeAddr.cc:187:            ZmqPGM_LOG_DEBUG("pgm_getnodeaddr() failed: %s",
    zmq_pgm/src/ZmqPGMGetNodeAddr.cc:199:            ZmqPGM_LOG_DEBUG("pgm_getnodeaddr() failed: %s",
    zmq_pgm/src/ZmqPGMGetNodeAddr.cc:224:        ZmqPGM_LOG_DEBUG("pgm_getnodeaddr() failed: %s", (*error)->message.ndata());
    zmq_pgm/src/ZmqPGMGetNodeAddr.cc:246:        ZmqPGM_LOG_DEBUG("pgm_getnodeaddr() failed: %s", (*error)->message.ndata());
    zmq_pgm/src/ZmqPGMGetNodeAddr.cc:286:    if (!getnodeaddr (family, &result, error)) {
    zmq_pgm/src/CMakeLists.txt:17:  ZmqPGMInetNetwork.cc
    zmq_pgm/src/ZmqPGMFramework_.hh:59:#include "ZmqPGMInetNetwork_.hh"
    zmq_pgm/src/ZmqPGMRx.cc:133:    options.mifIndex(sendGroup.gsr_interface);
    zmq_pgm/src/ZmqPGMRx.cc:140:    options.mif(interfaceIP(sendGroup.gsr_addr));
    zmq_pgm/src/ZmqPGMRx.cc:141:    if (!alert) options.mreq(ZiMReq{multicast, interfaceIP(group.gsr_addr)});
      if (pton4(host, v4)) {
        out = v4;
        return true;
      }
      in6_addr v6;
      if (pton6(host, v6)) {
        out = v6;
        return true;
      }
      return false;
    }
    
    int ZiIP::resolve_(Zi::Hostname host, ZeError *e)
    {
    #ifndef _WIN32
      ZuCSpan text{host};
    #else
      Zi::Name name{host};
      ZuCSpan text{name};
    #endif
      if (parse(*this, text)) return Zi::OK;
    
      ZeError error;
      // ZmBlock waits for the resolver completion while the result storage is live.
      // @z{push; disable: escaping_callback_borrow}
      bool ok = ZmBlock<bool>{}([this, host = ZuMv(host), &error](auto wake) mutable {
        ZiResolver::resolve(ZuMv(host),
          ZiResolver_::ResolveFn{[this, &error, wake](auto result) mutable {
        if (result.template is<ZiResolver_::Event>()) {
          error = result.template p<ZiResolver_::Event>();
          wake(false);
          return false;
        }
        if (result.template is<void>()) return false;
        auto ip = result.template p<ZiIP>();
        *this = ip;
        wake(true);
        return false;
          }});
      });
      // @z{pop}
      if (ok) return Zi::OK;
      if (e) *e = error;
      return Zi::IOError;
    }
    
    ZiIP::Hostname ZiIP::name(ZeError *e)
    {
      Hostname name;
      ZeError error;
      // ZmBlock waits for the resolver completion while the result storage is live.
    111:ifa_flags_to_string (
    143:interface_req_to_string (
    164:gsrToString (
    184:addrinfoToString (
    217:printInterfaces (void)
    309:is_in_net (
    337:is_in_net6 (
    386:parse_interface (
    1134:parse_group (
    1468:set_default_multicast_group (
    1504:resolve_af_from_entity (
    1569:resolve_af_from_interface (
    1591:resolve_af_from_node (
    1623:resolve_interface (
    1714:parse_receive_entity (
    1830:parse_send_entity (
    1973:is_network_char (
    1989:network_parse (
    2129:getAddrInfo (
    2170:freeAddrInfo (
                           : "");
                if (NULL != error)
                    ZmqPGM_LOG_DEBUG ("parse_interface() failed: %s",
                      (*error)->message.ndata());
                return false;
            }
            memcpy (addr, &sa6_addr, sizeof (sa6_addr));
    
            check_inet6_network = true;
            check_addr = true;
        }
    
    /* numeric host with scope id, e.g. abcd::1%eth0 */
        if (!check_addr)
        {
            char errbuf[1024];
            struct addrinfo hints = {
                .ai_flags    = AI_ADDRCONFIG | AI_NUMERICHOST,
                  /* AI_V4MAPPED is unhelpful */
                .ai_family    = family,
                .ai_socktype    = SOCK_STREAM,
                  /* not really, SOCK_RAW */
                .ai_protocol    = IPPROTO_TCP,
                  /* not really, IPPROTO_PGM */
            }, *res;
            const int eai = getaddrinfo (ifname, NULL, &hints, &res);
            switch (eai) {
            case 0:
                if (AF_INET == res->ai_family &&
                    IN_MULTICAST(ZuBE<uint32_t> (((struct sockaddr_in*)(
                      res->ai_addr))->sin_addr.s_addr)))
                {
                    setError (error,
                             ZmqPGM_ERROR_DOMAIN_IF,
                             ZmqPGM_ERROR_XDEV,
                             ZmqPGM_TR("Expecting interface address, found IPv4 "
                               "multicast address %s%s%s"),
                             ifname ? "\"" : "", ifname ? ifname :
                               "(null)", ifname ? "\"" : "");
                    freeaddrinfo (res);
                    if (NULL != error)
                        ZmqPGM_LOG_DEBUG ("parse_interface() failed: %s",
                          (*error)->message.ndata());
                    return false;
                }
                else if (AF_INET6 == res->ai_family &&
                     IN6_IS_ADDR_MULTICAST(&((struct
                       sockaddr_in6*)res->ai_addr)->sin6_addr))
                {
                    setError (error,
                             ZmqPGM_ERROR_DOMAIN_IF,
                             ZmqPGM_ERROR_XDEV,
                             ZmqPGM_TR("Expecting interface address, found IPv6 "
                               "multicast address %s%s%s"),
                             ifname ? "\"" : "", ifname ? ifname :
                               "(null)", ifname ? "\"" : "");
                    freeaddrinfo (res);
                    if (NULL != error)
                        ZmqPGM_LOG_DEBUG ("parse_interface() failed: %s",
                          (*error)->message.ndata());
                    return false;
                }
    
                memcpy (addr, res->ai_addr, sockaddrLen (res->ai_addr));
                freeaddrinfo (res);
                check_addr = true;
                break;
                             ZmqPGM_TR("Network name resolves to non-internet "
                               "protocol address family %s%s%s"),
                             ifname ? "\"" : "", ifname ? ifname :
                               "(null)", ifname ? "\"" : "");
                    if (NULL != error)
                        ZmqPGM_LOG_DEBUG ("parse_interface() failed: %s",
                          (*error)->message.ndata());
                    return false;
                }
            }
        }
    
    /* hostname lookup with potential DNS delay or error */
        if (!check_addr)
        {
            char errbuf[1024];
            struct addrinfo hints = {
                .ai_flags    = AI_ADDRCONFIG,    /* AI_V4MAPPED is unhelpful */
                .ai_family    = family,
                .ai_socktype    = SOCK_STREAM,        /* not really, SOCK_RAW */
                .ai_protocol    = IPPROTO_TCP,        /* not really, IPPROTO_PGM */
            }, *result, *res;
            const int eai = getaddrinfo (ifname, NULL, &hints, &result);
            switch (eai) {
            case 0:
    /* NB: getaddrinfo may return multiple addresses, one per interface & family.
     * The sorting order of the list defined by RFC 3484 and /etc/gai.conf.
     *
     * Ex.  hinano 127.0.1.1        // default Linux DHCP address due to lack of IPv4 link-local
     * addressing
     *      hinano 10.6.15.88       // IPv4 address provided by DHCP
     *
     * Address 127.0.1.1 should be ignored as it is not multicast capable.
     */
                if (NULL != result->ai_next) /* more than one result */
                {
                    addr_cnt = 0;
                    for (res = result; NULL != res; res = res->ai_next)
                    {
                        if ((AF_INET == res->ai_family &&
                          IN_MULTICAST(ZuBE<uint32_t> (((struct sockaddr_in*)(
                          res->ai_addr))->sin_addr.s_addr))) ||
                            (AF_INET6 == res->ai_family &&
                              IN6_IS_ADDR_MULTICAST(&((struct
                              sockaddr_in6*)res->ai_addr)->sin6_addr)))
                            continue;
                        addr_cnt++;
                    }
                    ZmqPGM_LOG_DEBUG ("getaddrinfo() returned %d addresses.",
                      addr_cnt);
                    if (addr_cnt > 1) /* copy all valid entries onto the stack */
                    {
            default:
                setError (error,
                         ZmqPGM_ERROR_DOMAIN_IF,
                         ZmqPGM_ERROR_NODEV,
                         ZmqPGM_TR("Network name resolves to non-internet protocol "
                           "address family %s%s%s"),
                         group ? "\"" : "", group ? group : "(null)", group ? "\"" :
                           "");
                if (NULL != error)
                    ZmqPGM_LOG_DEBUG ("parse_group() failed: %s",
                      (*error)->message.ndata());
                return false;
            }
        }
    
    /* lookup group through name service */
        struct addrinfo hints = {
            .ai_flags    = AI_ADDRCONFIG,    /* AI_V4MAPPED is unhelpful */
            .ai_family    = family,
            .ai_socktype    = SOCK_STREAM,        /* not really, SOCK_RAW */
            .ai_protocol    = IPPROTO_TCP,        /* not really, IPPROTO_PGM */
        }, *result, *res;
    
        const int eai = getaddrinfo (group, NULL, &hints, &result);
        if (0 != eai) {
            char errbuf[1024];
            setError (error,
                     ZmqPGM_ERROR_DOMAIN_IF,
                     errorFromEaiErrno (eai, errno),
                     ZmqPGM_TR("Resolving receive group: %s(%d)"),
                     gaiStrerrorS (errbuf, sizeof (errbuf), eai),
                     eai);
            if (NULL != error)
                ZmqPGM_LOG_DEBUG ("parse_group() failed: %s", (*error)->message.ndata());
            return false;
        }
    
    /* NB: getaddrinfo may return multiple addresses, one per interface & family, only the first
     * return result is used.  The sorting order of the list defined by RFC 3484 and /etc/gai.conf
     */
        for (res = result; NULL != res; res = res->ai_next)
        {
            if ((AF_INET6 != family && IN_MULTICAST(ZuBE<uint32_t> (((const struct
              sockaddr_in*)res->ai_addr)->sin_addr.s_addr))) ||
                (AF_INET  != family && IN6_IS_ADDR_MULTICAST(&((struct
    ✓ • 0ms

## Activity

    $ cd zmq_pgm/src; sed -n '386,432p;810,912p;1134,1219p;1364,1465p' ZmqPGMIF.cc; rg -n 'addr_cnt|addr_list|addr_array|check_addr|check_inet|ifname' ZmqPGMIF.cc | tail -49; rg -n 'getMulticast|[mM]ulticastEnabled|multicastEnabled|MulticastEnabled|getMulticastEnabled|multicastEnabledNodeAddr' *.cc; rg -n 'v4\(|v6\(|multicast|family\(|parse\(' ../../zi/src/ZiIP.hh | head -38; rg -n 'class ZiSockAddr|sockaddr\b|addr\(' ../../zi/src/ZiSockAddr.hh | head -40
    parse_interface (
        int                family,
          /* AF_UNSPEC | AF_INET | AF_INET6 */
        const char*          __restrict__    ifname,            /* NULL terminated */
        struct InterfaceSpec* __restrict__    ir,
          /* location to write interface details to */
        Error**          __restrict__    error
        )
    {
        ZtArray<sockaddr_storage, ZtArrayHeapID<"Zmq.PGM.IfAddr">> addresses;
        bool check_inet_network = false, check_inet6_network = false;
        bool check_addr = false;
        bool check_ifname = false;
        char literal[1024];
        struct in_addr in_addr;
        struct sockaddr_in6 sa6_addr;
        struct IfAddrs *ifap, *ifa;
        struct sockaddr_storage addr_storage, *addr = &addr_storage;
        unsigned addr_cnt = 1, interface_matches = 0;
    
    /* pre-conditions */
        ZmAssert(AF_INET == family || AF_INET6 == family || AF_UNSPEC == family);
        ZmAssert(NULL != ifname);
        ZmAssert(NULL != ir);
    
        ZmqPGM_LOG_DEBUG ("parse_interface (family:%s ifname:%s%s%s ir:%p error:%p)",
            familyString (family),
            ifname ? "\"" : "", ifname ? ifname : "(null)", ifname ? "\"" : "",
            (const void*)ir,
            (const void*)error);
    
    /* Strip any square brackets for IPv6 early evaluation.  RFC 2732 defines the
     * term "ipv6reference" for a IPv6 literal address enclosed in square brackets.
     */
        if (AF_INET != family &&
            '[' == ifname[0])
        {
            const size_t ifnamelen = strlen (ifname);
            if (']' == ifname[ ifnamelen - 1 ]) {
                strncpyS (literal, sizeof (literal), ifname + 1, ifnamelen - 2);
                ZmqPGM_LOG_DEBUG
                  ("Attempting to parse interface as IPv6 literal address \"%s\".",
                  literal);
                family = AF_INET6;        /* force IPv6 evaluation */
                check_inet6_network = true;    /* may be a network IP or CIDR block */
                check_addr = true;        /* cannot be not a name */
                ifname = literal;
                break;
    
    #if defined(EAI_NODATA) && EAI_NODATA != EAI_NONAME
            case EAI_NODATA:
    #endif
            case EAI_NONAME:
                check_ifname = true;
                break;
    
    #ifndef _WIN32
    /* Windows does not implement EAI_SYSTEM, everything is in the WSA domain.
     * Ubuntu 13.04 returns EAI_SYSTEM+ENOENT on IPv4 whilst IPv6 on a non-
     * capable network returns EAI_SYSTEM+ETIMEDOUT for dual-stack "wlan0".
     */
            case EAI_SYSTEM:
                if (ENOENT == errno || ETIMEDOUT == errno) {
                    check_ifname = true;
                } else {
                    setError (error,
                             ZmqPGM_ERROR_DOMAIN_IF,
                             errorFromEaiErrno (eai, errno),
                             ZmqPGM_TR("Internet host resolution system error: "
                               "%s(%d)"),
                             strerrorS (errbuf, sizeof (errbuf), errno),
                             errno);
                    if (NULL != error)
                        ZmqPGM_LOG_DEBUG ("parse_interface() failed: %s",
                          (*error)->message.ndata());
                    return false;
                }
                break;
    #endif
    
            default:
                setError (error,
                         ZmqPGM_ERROR_DOMAIN_IF,
                         errorFromEaiErrno (eai, errno),
                         ZmqPGM_TR("Internet host resolution: %s(%d)"),
                         gaiStrerrorS (errbuf, sizeof (errbuf), eai),
                         eai);
                if (NULL != error)
                    ZmqPGM_LOG_DEBUG ("parse_interface() failed: %s",
                      (*error)->message.ndata());
                return false;
            }
        }
    
    /* iterate through interface list and match device name, ip or net address */
        if (!getIfAddrs (&ifap, error)) {
            prefixError (error,
                    ZmqPGM_TR("Enumerating network interfaces: "));
            if (NULL != error)
                ZmqPGM_LOG_DEBUG ("parse_interface() failed: %s",
                  (*error)->message.ndata());
            return false;
        }
    
        for (ifa = ifap; ifa; ifa = ifa->ifa_next)
        {
            if (NULL == ifa->ifa_addr)
                continue;
    
            switch (ifa->ifa_addr->sa_family) {
    /* ignore raw entries on Linux */
    #ifdef AF_PACKET
            case AF_PACKET:
                continue;
    #endif
            case AF_INET:
                if (AF_INET6 == family)
                    continue;
                break;
            case AF_INET6:
                if (AF_INET == family)
                    continue;
                break;
            default:
                continue;
            }
    
            const unsigned ifindex = ifNametoindex (ifa->ifa_addr->sa_family, ifa->ifa_name);
    /* Some faulty systems may fail, handle this situation without raising an assertion. */
            const bool has_valid_if_name = (ifindex > 0);
    
    /* check numeric host */
            if (check_addr)
            {
                for (unsigned i = 0; i < addr_cnt; i++)
                {
                    if (0 == sockaddrCmp (ifa->ifa_addr,
                      (const struct sockaddr*)&addr[i]))
                    {
                        if (!has_valid_if_name)
                            ZmqPGM_WARN (ZmqPGM_TR(
                              "Interface %s does not resolve to an interface "
                              "index, multicast traffic will follow the "
                              "systems routing table and may appear on a "
                              "different network than specified."),
                              ir->ir_name);
                        strncpyS (ir->ir_name, IF_NAMESIZE, ifa->ifa_name,
                          _TRUNCATE);
                        ir->ir_flags = ifa->ifa_flags;
                        if (ir->ir_flags & IFF_LOOPBACK)
    parse_group (
        const int          family,    /* AF_UNSPEC | AF_INET | AF_INET6 */
        const char*     __restrict__ group,    /* NULL terminated */
        struct sockaddr* __restrict__ addr,
          /* pointer to sockaddr_storage for writing */
        Error**     __restrict__ error
        )
    {
    /* pre-conditions */
        ZmAssert(AF_INET == family || AF_INET6 == family || AF_UNSPEC == family);
        ZmAssert(NULL != group);
        ZmAssert(NULL != addr);
    
        ZmqPGM_LOG_DEBUG ("parse_group (family:%s group:%s%s%s addr:%p error:%p)",
            familyString (family),
            group ? "\"" : "", group ? group : "(null)", group ? "\"" : "",
            (const void*)addr,
            (const void*)error);
    
    /* strip any square brackets for early IPv6 literal evaluation */
        if (AF_INET != family &&
            '[' == group[0])
        {
            const size_t grouplen = strlen(group);
            if (']' == group[ grouplen - 1 ]) {
                char literal[1024];
                strncpyS (literal, sizeof (literal), group + 1, grouplen - 2);
                if (inetPton (AF_INET6, literal, &((struct sockaddr_in6*)addr)->sin6_addr)
                  &&
                    IN6_IS_ADDR_MULTICAST(&((struct sockaddr_in6*)addr)->sin6_addr))
                {
                    addr->sa_family = AF_INET6;
                    ((struct sockaddr_in6*)addr)->sin6_port = 0;
                    ((struct sockaddr_in6*)addr)->sin6_flowinfo = 0;
                    ((struct sockaddr_in6*)addr)->sin6_scope_id = 0;
    #ifdef IF_DEBUG
                    {
                        char multicast_group[1024];
                        if (0 != sockaddrNtop (addr, multicast_group,
                          sizeof (multicast_group)))
                            multicast_group[0] = 0;
                        ZmqPGM_LOG_DEBUG ("parse_group() evaluated as \"%s\".",
                          multicast_group);
                    }
    #endif
                    return true;
                }
            }
        }
    
    /* IPv4 address */
        if (AF_INET6 != family &&
            inetPton (AF_INET, group, &((struct sockaddr_in*)addr)->sin_addr) &&
            IN_MULTICAST(ZuBE<uint32_t> (((struct sockaddr_in*)addr)->sin_addr.s_addr)))
        {
            addr->sa_family = AF_INET;
    #ifdef IF_DEBUG
            {
                char multicast_group[1024];
                if (0 != sockaddrNtop (addr, multicast_group, sizeof (multicast_group)))
                    multicast_group[0] = 0;
                ZmqPGM_LOG_DEBUG ("parse_group() evaluated as \"%s\".", multicast_group);
            }
    #endif
            return true;
        }
        if (AF_INET  != family &&
            inetPton (AF_INET6, group, &((struct sockaddr_in6*)addr)->sin6_addr) &&
            IN6_IS_ADDR_MULTICAST(&((struct sockaddr_in6*)addr)->sin6_addr))
        {
            addr->sa_family = AF_INET6;
            ((struct sockaddr_in6*)addr)->sin6_port = 0;
            ((struct sockaddr_in6*)addr)->sin6_flowinfo = 0;
            ((struct sockaddr_in6*)addr)->sin6_scope_id = 0;
    #ifdef IF_DEBUG
            {
                char multicast_group[1024];
                if (0 != sockaddrNtop (addr, multicast_group, sizeof (multicast_group)))
                    multicast_group[0] = 0;
                ZmqPGM_LOG_DEBUG ("parse_group() evaluated as \"%s\".", multicast_group);
            }
    #endif
            return true;
        }
    
    /* NSS network */
     * return result is used.  The sorting order of the list defined by RFC 3484 and /etc/gai.conf
     */
        for (res = result; NULL != res; res = res->ai_next)
        {
            if ((AF_INET6 != family && IN_MULTICAST(ZuBE<uint32_t> (((const struct
              sockaddr_in*)res->ai_addr)->sin_addr.s_addr))) ||
                (AF_INET  != family && IN6_IS_ADDR_MULTICAST(&((struct
                  sockaddr_in6*)res->ai_addr)->sin6_addr)))
            {
    /* return first multicast result */
                memcpy (addr, res->ai_addr, res->ai_addrlen);
                freeaddrinfo (result);
    #ifdef IF_DEBUG
                {
                    char multicast_group[1024];
                    if (0 != sockaddrNtop (addr, multicast_group,
                      sizeof (multicast_group)))
                        multicast_group[0] = 0;
                    ZmqPGM_LOG_DEBUG ("parse_group() evaluated as \"%s\".",
                      multicast_group);
                }
    #endif
                return true;
            }
        }
    
        setError (error,
                 ZmqPGM_ERROR_DOMAIN_IF,
                 ZmqPGM_ERROR_INVAL,
                 ZmqPGM_TR("Unresolvable receive group %s%s%s"),
                 group ? "\"" : "", group ? group : "(null)", group ? "\"" : "");
        freeaddrinfo (result);
        if (NULL != error)
            ZmqPGM_LOG_DEBUG ("parse_group() failed: %s", (*error)->message.ndata());
        return false;
    }
    
    /* parse an interface entity from a network parameter.
     *
     * family can be unspecified - AF_UNSPEC, can return interfaces with the unspecified
     * address family
     *
     * examples:  "eth0"
     *           "hme0,hme1"
     *           "qe0,qe1,qe2"
     *           "qe0,qe2,qe2"    => valid even though duplicate interface name
     *
     * returns TRUE on success with device_list containing double linked list of devices as
     * sockaddr/idx pairs.  returns FALSE on error, including multiple matching adapters.
     *
     * memory ownership of linked list is passed to caller and must be freed with pgm_free
     * and the pgm_list_free* api.
     */
    
    // Preserve empty comma-delimited fields and the legacy ten-field limit.
    static ZuArray<ZuCSpan, 10> groupTokens(ZuCSpan rest)
    {
        ZuArray<ZuCSpan, 10> tokens;
        if (!rest) return tokens;
        while (tokens.length() < 9) {
            auto size = rest.length();
            auto field = ZuTokenizer::Delimited<','>::next(rest);
            tokens.push(field);
            if (field.length() == size) return tokens;
            if (!rest) break;
        }
        tokens.push(rest);
        return tokens;
    }
    
    static bool
    parse_interface_entity(int family, const char* entity, Interfaces& interfaces, Error** error)
    {
        ZmAssert(!interfaces);
        if (!entity) {
            InterfaceSpec ir{};
            ir.ir_addr.ss_family = family;
            interfaces.push(ir);
            return true;
        }
    
        for (auto field : groupTokens(ZuCSpan{entity, strlen(entity)})) {
            ZtString<> token = field;
            InterfaceSpec ir{};
            Error* parseError = nullptr;
            if (!parse_interface(family, token, &ir, &parseError)) {
                if (!parseError || parseError->code != ZmqPGM_ERROR_NOTUNIQ) {
                    propagateError(error, parseError);
                    interfaces.clear();
                    return false;
                }
                ir.ir_addr.ss_family = AF_UNSPEC;
                errorFree(parseError);
            }
            interfaces.push(ir);
        }
        return true;
    }
    
    /* With type-punning safe code copy the default multicast group into the provided
     * sockaddr pointer.  The compiler will clean up the redundancy.
     */
    518:                           "(null)", ifname ? "\"" : "");
    534:                         ifname ? "\"" : "", ifname ? ifname :
    535:                           "(null)", ifname ? "\"" : "");
    545:            check_addr = true;
    574:    if (!(check_inet_network || check_inet6_network))
    576:        const struct NetEntry* ne = getnetbyname (ifname);
    590:                             ifname ? "\"" : "", ifname ? ifname :
    591:                               "(null)", ifname ? "\"" : "");
    606:                             ifname ? "\"" : "", ifname ? ifname :
    607:                               "(null)", ifname ? "\"" : "");
    613:                check_inet_network = true;
    614:                check_addr = true;
    624:                           ifname ? "\"" : "", ifname ? ifname :
    625:                         "(null)", ifname ? "\"" : "");
    638:                             ifname ? "\"" : "", ifname ? ifname :
    639:                               "(null)", ifname ? "\"" : "");
    652:                             ifname ? "\"" : "", ifname ? ifname :
    653:                               "(null)", ifname ? "\"" : "");
    659:                check_inet6_network = true;
    660:                check_addr = true;
    670:                         ifname ? "\"" : "", ifname ? ifname :
    671:                           "(null)", ifname ? "\"" : "");
    681:    if (!check_addr)
    690:        const int eai = getaddrinfo (ifname, NULL, &hints, &result);
    704:                addr_cnt = 0;
    714:                    addr_cnt++;
    717:                  addr_cnt);
    718:                if (addr_cnt > 1) /* copy all valid entries onto the stack */
    721:                    addresses.length(addr_cnt, true);
    738:                    check_addr = true;
    741:                else if (1 == addr_cnt) /* find matching entry */
    758:                else /* addr_cnt == 0 ∴  use last entry */
    762:                    addr_cnt++;
    782:                         ifname ? "\"" : "", ifname ? ifname :
    783:                           "(null)", ifname ? "\"" : "");
    799:                         ifname ? "\"" : "", ifname ? ifname :
    800:                           "(null)", ifname ? "\"" : "");
    809:            check_addr = true;
    816:            check_ifname = true;
    826:                check_ifname = true;
    895:        if (check_addr)
    897:            for (unsigned i = 0; i < addr_cnt; i++)
    930:                            ifname, interface_req_to_string (ir, s,
    940:        if (check_inet_network &&
    998:        if (check_inet6_network &&
    1061:        if (check_ifname)
    1063:            if (0 != strcmp (ifname, ifa->ifa_name))
    1093:                 ifname ? "\"" : "", ifname ? ifname : "(null)", ifname ? "\"" : "");
    1105:            ifname, interface_req_to_string (ir, s, sizeof (s)));
    ZmqPGMSocket.cc:367:    if (wildcard && !getMulticastEnabledNodeAddr(family, addr, sizeof(send_addr), error)) {
    ZmqPGMIF.cc:279:        getMulticastEnabledNodeAddr (addr->sa_family, (struct sockaddr*)&ifaddr,
    ZmqPGMIF.cc:1597:    if (!getMulticastEnabledNodeAddr (AF_UNSPEC, (struct sockaddr*)&addr, sizeof(addr),
    ZmqPGMIF.cc:1633:        if (!getMulticastEnabledNodeAddr (address_family, (struct sockaddr*)&addr,
    ZmqPGMGetNodeAddr.cc:275:getMulticastEnabledNodeAddr (
    103:  bool v4() const { return m_addr.type() == V4; }
    104:  bool v6() const { return m_addr.type() == V6; }
    244:  bool multicast() const {
    264:  static bool parse(ZiIP &, ZuCSpan);
    rg: ../../zi/src/ZiSockAddr.hh: IO error for operation on ../../zi/src/ZiSockAddr.hh: No such file or directory (os error 2)
    ✓ • 0ms

## Activity

    $ sed -n '275,355p' zmq_pgm/src/ZmqPGMGetNodeAddr.cc; sed -n '1589,1675p' zmq_pgm/src/ZmqPGMIF.cc; sed -n '98,124p;235,276p' zi/src/ZiIP.hh; rg 'class .*ZiSockAddr|struct .*ZiSockAddr' zi/src; rg 'ifa->ifa_(addr|netmask)' zmq_pgm/src/ZmqPGM{IndexToAddr,IF}.cc | head -26; sed -n '28,78p' zmq_pgm/src/ZmqPGMIF.cc; cat zmq_pgm/src/ZmqPGMGetNodeAddr_.hh | tail -25; rg 'struct IfAddrs|freeifaddrs' zmq_pgm/src --glob '!ZmqPGMGetIfAddrs*' | cut -d: -f1 | sort -u
    getMulticastEnabledNodeAddr (
        const sa_family_t       family,
          /* requested address family, AF_INET, AF_INET6, or AF_UNSPEC */
        struct sockaddr*  __restrict__ addr,
        const socklen_t           cnt,        /* size of address pointed to by addr */
        Error**      __restrict__ error
        )
    {
        struct addrinfo *result, *res;
        struct IfAddrs *ifap, *ifa;
    
        if (!getnodeaddr (family, &result, error)) {
            prefixError (error,
                    ZmqPGM_TR("Enumerating node address: "));
            return false;
        }
    /* iff one address return that independent of multicast support */
        if (NULL == result->ai_next) {
            if (!(cnt >= (socklen_t)result->ai_addrlen)) return false;
            memcpy (addr, result->ai_addr, result->ai_addrlen);
            freenodeaddr (result);
            return true;
        }
        if (!getIfAddrs (&ifap, error)) {
            prefixError (error,
                    ZmqPGM_TR("Enumerating network interfaces: "));
            return false;
        }
    
        for (res = result; NULL != res; res = res->ai_next)
        {
    /* for each node address find matching interface and test flags */
            for (ifa = ifap; ifa; ifa = ifa->ifa_next)
            {
                if (NULL == ifa->ifa_addr ||
                    0 != sockaddrCmp (ifa->ifa_addr, res->ai_addr))
                    continue;
                if (ifa->ifa_flags & IFF_MULTICAST) {
                    if (!(cnt >= (socklen_t)res->ai_addrlen)) return false;
                    memcpy (addr, res->ai_addr, res->ai_addrlen);
                    freenodeaddr (result);
                    return true;
                } else
                    break;
            }
    
    /* use last address as fallback */
            if (NULL == res->ai_next) {
                if (!(cnt >= (socklen_t)res->ai_addrlen)) return false;
                memcpy (addr, res->ai_addr, res->ai_addrlen);
                freenodeaddr (result);
                return true;
            }
        }
    
        freeifaddrs (ifap);
        freenodeaddr (result);
        return false;
    }
    
    /* eof */
    
    } // namespace Zmq::PGMImpl
    static
    bool
    resolve_af_from_node (
        int* address_family,
        Error** __restrict__    error
        )
    {
        struct sockaddr_storage addr;
        if (!getMulticastEnabledNodeAddr (AF_UNSPEC, (struct sockaddr*)&addr, sizeof(addr),
          error))
        {
            prefixError (error,
                    ZmqPGM_TR("Node primary node address family cannot be "
                      "determined: "));
            if (NULL != error)
                ZmqPGM_LOG_DEBUG ("resolve_interface() failed: %s",
                  (*error)->message.ndata());
            return false;
        }
        else
        {
            ZmqPGM_LOG_DEBUG ("Node primary node address family detected as %s.",
              familyString (addr.ss_family));
            *address_family = addr.ss_family;
            return true;
        }
    }
    
    /* resolve a non-unique interface decl using an address family, an empty decl
     * defaults to the node primary multicast-capable address.
     */
    
    static
    bool
    resolve_interface (
        const int        address_family,
        struct InterfaceSpec*    ir,
        Error** __restrict__    error
        )
    {
        if (0 == ir->ir_name[0])
        {
            ZmqPGM_LOG_DEBUG ("Interface is not specified, defaulting to node address.");
            struct sockaddr_storage addr;
            if (!getMulticastEnabledNodeAddr (address_family, (struct sockaddr*)&addr,
              sizeof(addr), error))
            {
                prefixError (error,
                        ZmqPGM_TR("Node primary node address cannot be "
                          "determined: "));
                if (NULL != error)
                    ZmqPGM_LOG_DEBUG ("resolve_interface() failed: %s",
                      (*error)->message.ndata());
            }
            else
            {
                {
                    char s[INET6_ADDRSTRLEN];
                    if (0 != sockaddrNtop ((struct sockaddr*)&addr, s, sizeof(s)))
                        s[0] = 0;
                    ZmqPGM_LOG_DEBUG ("Node primary node address detected as \"%s\".",
                      s);
                }
                ir->ir_interface = sockaddrScopeId ((struct sockaddr*)&addr);
                memcpy (&ir->ir_addr, &addr, sockaddrLen ((struct sockaddr*)&addr));
                return true;
            }
        }
        else
        {
            ZmqPGM_LOG_DEBUG
              ("Resolving interface \"%s\" with node address multicast group family %s.",
                ir->ir_name,
                familyString (address_family));
            struct InterfaceSpec resolved_interface;
            if (!parse_interface (address_family, ir->ir_name, &resolved_interface, error))
            {
                prefixError (error,
                        ZmqPGM_TR("Unique address cannot be determined for "
                          "interface %s%s%s: "),
                        ir->ir_name[0] ? "\"" : "", ir->ir_name[0] ? ir->ir_name :
                          "(null)", ir->ir_name[0] ? "\"" : "");
                if (NULL != error)
                    ZmqPGM_LOG_DEBUG ("resolve_interface() failed: %s",
                      (*error)->message.ndata());
            }
            else
        if (resolve(ZuFwd<S>(s), &e) != Zi::OK) throw e;
        return *this;
      }
    
      ZiIPType::T type() const { return m_addr.type(); }
      bool v4() const { return m_addr.type() == V4; }
      bool v6() const { return m_addr.type() == V6; }
      bool wildcard() const {
        switch (m_addr.type()) {
          case V4:
        return !m_addr.p<V4>().s_addr;
          case V6:
        return !memcmp(
          m_addr.p<V6>().s6_addr, &in6addr_any,
          sizeof(in6_addr));
          default:
        return true;
        }
      }
      bool loopback() const {
        switch (m_addr.type()) {
          case V4:
        return ZuBE(m_addr.p<V4>().s_addr) == INADDR_LOOPBACK;
          case V6:
        return !memcmp(
          m_addr.p<V6>().s6_addr, &in6addr_loopback,
          sizeof(in6_addr));
        s << "::";
        i += bestLen - 1;
        continue;
          }
          if (i && i != best + bestLen) s << ':';
          s << ZuBoxed(g[i]).hex<false>();
        }
      }
    
      bool multicast() const {
        switch (m_addr.type()) {
          case V4: {
        unsigned i = ZuBE(m_addr.p<V4>().s_addr) >> 24;
        return i >= 224 && i < 240;
          }
          case V6:
        return m_addr.p<V6>().s6_addr[0] == 0xff;
          default:
        return false;
        }
      }
    
      struct Traits : public ZuBaseTraits<ZiIP> { enum { IsPOD = 1 }; };
      friend Traits ZuTraitsType(ZiIP *);
    
      friend ZuPrintFn ZuPrintType(ZiIP *);
    
    public:
      // non-blocking numeric parse over a non-NUL-terminated span
      static bool parse(ZiIP &, ZuCSpan);
    
      template <typename S, ZuMatchString<S &&, int> = 0>
      int resolve(S &&s, ZeError *e = 0) {
        // blocks after numeric parsing; do not call from ZiResolver callbacks
        Zi::Hostname host{ZuFwd<S>(s)};
        return resolve_(ZuMv(host), e);
      }
      // blocks on async reverse lookup; do not call from ZiResolver callbacks
      Hostname name(ZeError *e = 0);
    
    private:
      ZiAPI int resolve_(Zi::Hostname host, ZeError *e);
    zi/src/ZiIP.hh:class ZiSockAddr {
    zmq_pgm/src/ZmqPGMIF.cc:        if (NULL == ifa->ifa_addr ||
    zmq_pgm/src/ZmqPGMIF.cc:             (ifa->ifa_addr->sa_family != AF_INET &&
    zmq_pgm/src/ZmqPGMIF.cc:              ifa->ifa_addr->sa_family != AF_INET6) )
    zmq_pgm/src/ZmqPGMIF.cc:        const unsigned int idx = NULL == ifa->ifa_addr ? 0 :
    zmq_pgm/src/ZmqPGMIF.cc:          ifNametoindex (ifa->ifa_addr->sa_family, ifa->ifa_name);
    zmq_pgm/src/ZmqPGMIF.cc:        getnameinfo (ifa->ifa_addr, sockaddrLen (ifa->ifa_addr),
    zmq_pgm/src/ZmqPGMIF.cc:        if (AF_INET6 == ifa->ifa_addr->sa_family) {
    zmq_pgm/src/ZmqPGMIF.cc:                (unsigned)sockaddrPrefixlen (ifa->ifa_netmask),
    zmq_pgm/src/ZmqPGMIF.cc:                (unsigned)sockaddrScopeId (ifa->ifa_addr));
    zmq_pgm/src/ZmqPGMIF.cc:            getnameinfo (ifa->ifa_netmask, sockaddrLen (ifa->ifa_netmask),
    zmq_pgm/src/ZmqPGMIF.cc:        if (NULL == ifa->ifa_addr)
    zmq_pgm/src/ZmqPGMIF.cc:        switch (ifa->ifa_addr->sa_family) {
    zmq_pgm/src/ZmqPGMIF.cc:        const unsigned ifindex = ifNametoindex (ifa->ifa_addr->sa_family, ifa->ifa_name);
    zmq_pgm/src/ZmqPGMIF.cc:                if (0 == sockaddrCmp (ifa->ifa_addr,
    zmq_pgm/src/ZmqPGMIF.cc:                    memcpy (&ir->ir_addr, ifa->ifa_addr,
    zmq_pgm/src/ZmqPGMIF.cc:                      sockaddrLen (ifa->ifa_addr));
    zmq_pgm/src/ZmqPGMIF.cc:            AF_INET == ifa->ifa_addr->sa_family)
    zmq_pgm/src/ZmqPGMIF.cc:              ZuBE<uint32_t> (((struct sockaddr_in*)ifa->ifa_addr)->sin_addr.s_addr)
    zmq_pgm/src/ZmqPGMIF.cc:              sockaddr_in*)ifa->ifa_netmask)->sin_addr.s_addr) };
    zmq_pgm/src/ZmqPGMIF.cc:                memcpy (&ir->ir_addr, ifa->ifa_addr, sockaddrLen (ifa->ifa_addr));
    zmq_pgm/src/ZmqPGMIF.cc:            AF_INET6 == ifa->ifa_addr->sa_family &&
    zmq_pgm/src/ZmqPGMIF.cc:            ((struct sockaddr_in6*)ifa->ifa_addr)->sin6_scope_id ==
    zmq_pgm/src/ZmqPGMIF.cc:              ((struct sockaddr_in6*)ifa->ifa_addr)->sin6_addr;
    zmq_pgm/src/ZmqPGMIF.cc:              sockaddr_in6*)ifa->ifa_netmask)->sin6_addr;
    zmq_pgm/src/ZmqPGMIF.cc:                memcpy (&ir->ir_addr, ifa->ifa_addr, sockaddrLen (ifa->ifa_addr));
    zmq_pgm/src/ZmqPGMIF.cc:                memcpy (&ir->ir_addr, ifa->ifa_addr, sockaddrLen (ifa->ifa_addr));
    #include <stdio.h>
    #ifndef _WIN32
    #ifdef _AIX
    #       define IP_MULTICAST
    #endif
    #    include <arpa/inet.h>
    #    include <sys/types.h>
    #    include <sys/socket.h>
    #    include <netdb.h>        /* _GNU_SOURCE for EAI_NODATA */
    #endif
    #include <zof/ZuTokenizer.hh>
    #include <zof/ZtArray.hh>
    #include <zof/ZtString.hh>
    
    #include "ZmqPGMI18n_.hh"
    #include "ZmqPGMFramework_.hh"
    #include "ZmqPGMInetLnaOf_.hh"
    #include "ZmqPGMIF.hh"
    
    namespace Zmq::PGMImpl {
    
    #define IF_DEBUG
    
    /* temporary structure to contain interface name whilst address family
     * has not been resolved.
     */
    struct InterfaceSpec {
        char            ir_name[IF_NAMESIZE];
        unsigned int        ir_flags;        /* from SIOCGIFFLAGS */
        unsigned int        ir_interface;        /* interface index */
        struct sockaddr_storage    ir_addr;        /* interface address */
    };
    
    using Interfaces = ZtArray<InterfaceSpec, ZtArrayHeapID<"Zmq.PGM.Interface">>;
    using Groups = AddrInfo::Groups;
    
    
    constexpr unsigned InterfaceTextSize = IF_NAMESIZE + INET6_ADDRSTRLEN +
        sizeof("ir_name: \"\", ir_flags: \"\", ir_interface: , ir_addr: \"\"") - 1 +
        sizeof("4294967295") - 1 + sizeof("UP,LOOPBACK,BROADCAST,MULTICAST") - 1;
    
    
    /* locals */
    
    #ifndef _WIN32
    #    define IF_DEFAULT_GROUP    ((in_addr_t)0xefc00001) /* 239.192.0.1 */
    #else
    #    define IF_DEFAULT_GROUP    ((u_long)0xefc00001)
    #endif
    
    /* ff08::1 */
    #define ZmqPGMGetNodeAddr__HH
    
    #if !defined (ZmqPGMFramework_Inside) && !defined (ZmqPGM_COMPILATION)
    #    error "Only <ZmqPGMFramework_.hh> can be included directly."
    #endif
    
    
    #ifndef _WIN32
    #    include <sys/types.h>
    #    include <sys/socket.h>
    #    include <netdb.h>
    #endif
    #include "ZmqPGMTypes.hh"
    #include "ZmqPGMError.hh"
    
    namespace Zmq::PGMImpl {
    
     bool getnodeaddr (const sa_family_t, struct addrinfo**__restrict__, Error**__restrict__);
     void freenodeaddr (struct addrinfo*);
     bool getMulticastEnabledNodeAddr (const sa_family_t, struct sockaddr*__restrict__,
       const socklen_t, Error**__restrict__);
    
    } // namespace Zmq::PGMImpl
    
    #endif /* ZmqPGMGetNodeAddr__HH */
    zmq_pgm/src/ZmqPGMGetNodeAddr.cc
    zmq_pgm/src/ZmqPGMIF.cc
    zmq_pgm/src/ZmqPGMIndexToAddr.cc
    ✓ • 0ms

## Activity

    $ rg -A98 '^class ZiSockAddr' zi/src/ZiIP.hh | head -85; cat zmq_pgm/src/ZmqPGMIndexToAddr.cc | tail -79; rg 'getIfAddrs|freeifaddrs|ifNametoindex|IfAddrs|HAVE_GETNETENT|inetLnaOf' zmq_pgm/src/ZmqPGMIF.cc; rg 'GetIfAddrs|Mem|GetNetByName|NameToIndex|InetLnaOf|GetNodeAddr' zmq_pgm/PROVENANCE.md; rg 'ZiResolver|ZiIP::parse' zquic -g'*.cc' -g'!**/ext/**' | head -15; rg 'ZmqPGMGetIfAddrs_|ZmqPGMNameToIndex_|ZmqPGMGetNetByName_' zmq_pgm/src --glob '!ZmqPGM*_.hh'
    class ZiSockAddr {
    public:
      using Addr = ZuUnion<void, sockaddr_in, sockaddr_in6>;
      enum {
        Null = Addr::Index<void>{},
        V4 = Addr::Index<sockaddr_in>{},
        V6 = Addr::Index<sockaddr_in6>{}
      };
      ZuAssert(Null == ZiIPType::Null);
      ZuAssert(V4 == ZiIPType::V4);
      ZuAssert(V6 == ZiIPType::V6);
      enum { MaxLen = sizeof(sockaddr_in6) };
    
      ZiSockAddr() { null(); }
      ZiSockAddr(ZiIP ip, uint16_t port) { init(ip, port); }
    
      void null() {
        m_addr.type_(Null);
      }
      void init(ZiIPType::T type) {
        switch (type) {
          case ZiIPType::V4:
        m_addr.p<V4>(sockaddr_in{});
        memset(static_cast<void *>(&m_addr), 0, sizeof(sockaddr_in));
        m_addr.p<V4>().sin_family = AF_INET;
        break;
          case ZiIPType::V6:
        m_addr.p<V6>(sockaddr_in6{});
        memset(static_cast<void *>(&m_addr), 0, sizeof(sockaddr_in6));
        m_addr.p<V6>().sin6_family = AF_INET6;
        break;
          default:
        null();
        break;
        }
      }
      void sync() {
        switch (
          reinterpret_cast<const struct sockaddr *>(
        static_cast<const void *>(&m_addr))->sa_family) {
          case AF_INET:
        m_addr.type_(V4);
        break;
          case AF_INET6:
        m_addr.type_(V6);
        break;
          default:
        null();
        break;
        }
      }
      void init(ZiIP ip, uint16_t port) {
        switch (ip.type()) {
          case ZiIPType::V4:
        m_addr.p<V4>(sockaddr_in{});
        memset(&m_addr.p<V4>(), 0, sizeof(sockaddr_in));
        m_addr.p<V4>().sin_family = AF_INET;
        m_addr.p<V4>().sin_port = htons(port);
        m_addr.p<V4>().sin_addr = ip.inAddr();
        break;
          case ZiIPType::V6:
        m_addr.p<V6>(sockaddr_in6{});
        memset(&m_addr.p<V6>(), 0, sizeof(sockaddr_in6));
        m_addr.p<V6>().sin6_family = AF_INET6;
        m_addr.p<V6>().sin6_port = htons(port);
        m_addr.p<V6>().sin6_addr = ip.in6Addr();
        break;
          default:
        null();
        break;
        }
      }
    
      ZiIPType::T type() const {
        switch (m_addr.type()) {
          case V4:
        return m_addr.p<V4>().sin_family == AF_INET ?
          ZiIPType::V4 : ZiIPType::Null;
          case V6:
        return m_addr.p<V6>().sin6_family == AF_INET6 ?
          ZiIPType::V6 : ZiIPType::Null;
          default:
        return ZiIPType::Null;
        }
      }
    #include "ZmqPGMFramework_.hh"
    
    namespace Zmq::PGMImpl {
    
    //#define INDEXTOADDR_DEBUG
    
    
    /* interfaces indexes refer to the link layer, we want to find the internet layer address.
     * the big problem is that multiple IPv6 addresses can be bound to one link - called scopes.
     * we can just pick the first scope and let IP routing handle the rest.
     */
    
    bool
    ifIndextoaddr (
        const unsigned          ifindex,
        const sa_family_t      iffamily,
        const uint32_t          ifscope,
        struct sockaddr* __restrict__ ifsa,
        Error**     __restrict__ error
        )
    {
        if (!(NULL != ifsa)) return false;
    
        if (0 == ifindex)        /* any interface or address */
        {
            ifsa->sa_family = iffamily;
            switch (iffamily) {
            case AF_INET:
                ((struct sockaddr_in*)ifsa)->sin_addr.s_addr = INADDR_ANY;
                break;
    
            case AF_INET6:
                ((struct sockaddr_in6*)ifsa)->sin6_addr = in6addr_any;
                break;
    
            default:
                return false;
                break;
            }
            return true;
        }
    
        struct IfAddrs *ifap, *ifa;
        if (!getIfAddrs (&ifap, error)) {
            prefixError (error,
                     ZmqPGM_TR("Enumerating network interfaces: "));
            return false;
        }
    
        for (ifa = ifap; ifa; ifa = ifa->ifa_next)
        {
            if (NULL == ifa->ifa_addr ||
                ifa->ifa_addr->sa_family != iffamily)
                continue;
    
            const unsigned i = ifNametoindex (iffamily, ifa->ifa_name);
            ZmAssert(0 != i);
            if (i == ifindex)
            {
                if (ifscope && ifscope != sockaddrScopeId (ifa->ifa_addr))
                    continue;
                memcpy (ifsa, ifa->ifa_addr, sockaddrLen(ifa->ifa_addr));
                freeifaddrs (ifap);
                return true;
            }
        }
    
        setError (error,
                 ZmqPGM_ERROR_DOMAIN_IF,
                 ZmqPGM_ERROR_NODEV,
                 ZmqPGM_TR("No matching network interface index: %i"),
                 ifindex);
        freeifaddrs (ifap);
        return false;
    }
    
    /* eof */
    
    } // namespace Zmq::PGMImpl
        struct IfAddrs *ifap, *ifa;
        if (!getIfAddrs (&ifap, NULL))
              ifNametoindex (ifa->ifa_addr->sa_family, ifa->ifa_name);
        freeifaddrs (ifap);
        struct IfAddrs *ifap, *ifa;
    #ifdef HAVE_GETNETENT
    #endif /* HAVE_GETNETENT */
        if (!getIfAddrs (&ifap, error)) {
            const unsigned ifindex = ifNametoindex (ifa->ifa_addr->sa_family, ifa->ifa_name);
                        freeifaddrs (ifap);
                        freeifaddrs (ifap);
                        freeifaddrs (ifap);
            freeifaddrs (ifap);
        freeifaddrs (ifap);
    #ifdef HAVE_GETNETENT
    #endif /* HAVE_GETNETENT */
    | `mem.c` | `ZmqPGMMem.cc` |
    | `inet_lnaof.c` | `ZmqPGMInetLnaOf.cc` |
    | `getifaddrs.c` | `ZmqPGMGetIfAddrs.cc` |
    | `getnetbyname.c` | `ZmqPGMGetNetByName.cc` |
    | `getnodeaddr.c` | `ZmqPGMGetNodeAddr.cc` |
    | `nametoindex.c` | `ZmqPGMNameToIndex.cc` |
    | `include/impl/getifaddrs.h` | `ZmqPGMGetIfAddrs_.hh` |
    | `include/impl/getnetbyname.h` | `ZmqPGMGetNetByName_.hh` |
    | `include/impl/getnodeaddr.h` | `ZmqPGMGetNodeAddr_.hh` |
    | `include/impl/inet_lnaof.h` | `ZmqPGMInetLnaOf_.hh` |
    | `include/impl/mem.h` | `ZmqPGMMem_.hh` |
    | `include/impl/nametoindex.h` | `ZmqPGMNameToIndex_.hh` |
    | `include/pgm/mem.h` | `ZmqPGMMem.hh` |
    ✗ (1) • 0ms

## Activity

    $ rg -n 'sockaddr \*|len\(|size\(' zi/src/ZiIP.hh | tail -24; rg -n 'inetLna|inet_lna|Lnaof' zmq_pgm/src; sed -n '430,490p;930,948p;1055,1093p' zmq_pgm/src/ZmqPGMIF.cc; rg 'ifaddrs|IfAddrs|ifNametoindex|netent' zmq_pgm/src/*.hh; ls -l build/mq/bin/ZmqPGMTest; git status --short | tail -2
    320:      reinterpret_cast<const struct sockaddr *>(
    394:  struct sockaddr *sa() {
    397:    return reinterpret_cast<struct sockaddr *>(
    400:    return reinterpret_cast<struct sockaddr *>(
    406:  const struct sockaddr *sa() const {
    409:  int len() const {
    zmq_pgm/src/ZmqPGMInetLnaOf_.hh:3: * Portable implementation of inet_lnaof.
    zmq_pgm/src/ZmqPGMInetLnaOf_.hh:29:bool inetLnaof (struct in_addr* __restrict__ dst, const struct in_addr* __restrict__ src,
    zmq_pgm/src/ZmqPGMInetLnaOf_.hh:31:bool inet6Lnaof (struct in6_addr* __restrict__ dst, const struct in6_addr* __restrict__ src,
    zmq_pgm/src/ZmqPGMIF.cc:952:            if (!inetLnaof (&lna, &in_addr, &netmask) &&
    zmq_pgm/src/ZmqPGMIF.cc:1011:            if (!inet6Lnaof (&lna, &sa6_addr.sin6_addr, &netmask) &&
    zmq_pgm/src/ZmqPGMInetLnaOf.cc:3: * Portable implementation of inet_lnaof.
    zmq_pgm/src/ZmqPGMInetLnaOf.cc:33:/* Equivalent to the description of inet_lnaof(), extract the host
    zmq_pgm/src/ZmqPGMInetLnaOf.cc:35: *     hostaddr = inet_lnaof(addr)
    zmq_pgm/src/ZmqPGMInetLnaOf.cc:42:inetLnaof (
    zmq_pgm/src/ZmqPGMInetLnaOf.cc:61:inet6Lnaof (
                check_inet6_network = true;    /* may be a network IP or CIDR block */
                check_addr = true;        /* cannot be not a name */
                ifname = literal;
            }
        }
    
    /* Network address: e.g. 172.16.0.0, fc00::, or even fec0::%qe0 for scope.
     * For IPv4 use compatibiltiy API with in_addr in host byte order.
     */
        if (AF_INET6 != family && 0 == inetNetwork (ifname, &in_addr))
        {
    #ifdef IF_DEBUG
            [[maybe_unused]] struct in_addr t = { .s_addr = ZuBE<uint32_t> (in_addr.s_addr) };
            ZmqPGM_LOG_DEBUG ("IPv4 network address: %s", inet_ntoa (t));
    #endif
            if (IN_MULTICAST(in_addr.s_addr)) {
                setError (error,
                         ZmqPGM_ERROR_DOMAIN_IF,
                         ZmqPGM_ERROR_XDEV,
                         ZmqPGM_TR("Expecting network interface address, found IPv4 "
                           "multicast network %s%s%s"),
                         ifname ? "\"" : "", ifname ? ifname : "(null)", ifname ? "\""
                           : "");
                if (NULL != error)
                    ZmqPGM_LOG_DEBUG ("parse_interface() failed: %s",
                      (*error)->message.ndata());
                return false;
            }
    /* promote to sockaddr and avoid type punning */
            struct sockaddr_in s4;
            memset (&s4, 0, sizeof(s4));
            s4.sin_family = AF_INET;
            s4.sin_addr.s_addr = ZuBE<uint32_t> (in_addr.s_addr);
            memcpy (addr, &s4, sizeof(s4));
    
            check_inet_network = true;
            check_addr = true;
        }
    /* For IPv6 use an internal API that mimicks inet_network but works with sockaddr
     * instead of in6_addr, the promotion is required to save the scope identifier.
     */
        if (AF_INET != family && 0 == sa6Network (ifname, &sa6_addr))
        {
            if (IN6_IS_ADDR_MULTICAST(&sa6_addr.sin6_addr)) {
                setError (error,
                         ZmqPGM_ERROR_DOMAIN_IF,
                         ZmqPGM_ERROR_XDEV,
                         ZmqPGM_TR("Expecting network interface address, found IPv6 "
                           "multicast network %s%s%s"),
                         ifname ? "\"" : "", ifname ? ifname : "(null)", ifname ? "\""
                           : "");
                if (NULL != error)
                    ZmqPGM_LOG_DEBUG ("parse_interface() failed: %s",
                      (*error)->message.ndata());
                return false;
            }
            memcpy (addr, &sa6_addr, sizeof (sa6_addr));
    
            check_inet6_network = true;
            check_addr = true;
        }
                                ifname, interface_req_to_string (ir, s,
                                  sizeof (s)));
                        }
    #endif
                        return true;
                    }
                }
            }
    
    /* check network address */
            if (check_inet_network &&
                AF_INET == ifa->ifa_addr->sa_family)
            {
                const struct in_addr ifaddr  = { .s_addr =
                  ZuBE<uint32_t> (((struct sockaddr_in*)ifa->ifa_addr)->sin_addr.s_addr)
                  };
                const struct in_addr netmask = { .s_addr =
                  ZuBE<uint32_t> (((struct
                  sockaddr_in*)ifa->ifa_netmask)->sin_addr.s_addr) };
                    continue;
                }
            }
    skip_inet_network:
    
    /* check interface name */
            if (check_ifname)
            {
                if (0 != strcmp (ifname, ifa->ifa_name))
                    continue;
    
    /* skip devices that fail reverse name lookup */
                if (!has_valid_if_name)
                    continue;
                ir->ir_flags = ifa->ifa_flags;
    /* skip loopback and non-multicast capable devices */
                if ((ir->ir_flags & IFF_LOOPBACK) || !(ir->ir_flags & IFF_MULTICAST))
                    continue;
    
                interface_matches++;
                ir->ir_interface = ifindex;
                strncpyS (ir->ir_name, IF_NAMESIZE, ifa->ifa_name, _TRUNCATE);
                if (1 == interface_matches) {
                    memcpy (&ir->ir_addr, ifa->ifa_addr, sockaddrLen (ifa->ifa_addr));
                } else {
    /* one of many addresses, leave address undetermined. */
                    memset (&ir->ir_addr, 0, sizeof (struct sockaddr_storage));
                }
                continue;
            }
        }
    
        if (0 == interface_matches) {
            setError (error,
                     ZmqPGM_ERROR_DOMAIN_IF,
                     ZmqPGM_ERROR_NODEV,
                     ZmqPGM_TR("No matching non-loopback and multicast capable network "
                       "interface %s%s%s"),
                     ifname ? "\"" : "", ifname ? ifname : "(null)", ifname ? "\"" : "");
    zmq_pgm/src/ZmqPGMNameToIndex_.hh: unsigned ifNametoindex (const sa_family_t, const char*);
    zmq_pgm/src/ZmqPGMGetIfAddrs_.hh: * portable getifaddrs
    zmq_pgm/src/ZmqPGMGetIfAddrs_.hh:#ifndef ZmqPGMGetIfAddrs__HH
    zmq_pgm/src/ZmqPGMGetIfAddrs_.hh:#define ZmqPGMGetIfAddrs__HH
    zmq_pgm/src/ZmqPGMGetIfAddrs_.hh:namespace Zmq::PGMImpl { struct IfAddrs; }
    zmq_pgm/src/ZmqPGMGetIfAddrs_.hh:struct IfAddrs
    zmq_pgm/src/ZmqPGMGetIfAddrs_.hh:    struct IfAddrs        *ifa_next;    /* Pointer to the next structure.  */
    zmq_pgm/src/ZmqPGMGetIfAddrs_.hh:bool getIfAddrs (struct IfAddrs**__restrict__, Error**__restrict__);
    zmq_pgm/src/ZmqPGMGetIfAddrs_.hh:void freeifaddrs (struct IfAddrs*);
    zmq_pgm/src/ZmqPGMGetIfAddrs_.hh:#endif /* ZmqPGMGetIfAddrs__HH */
    zmq_pgm/src/ZmqPGMFramework_.hh:#include "ZmqPGMGetIfAddrs_.hh"
    -rwxrwxr-x 1 ubuntu ubuntu 666728 Dec 22 12:33 build/mq/bin/ZmqPGMTest
     M zmq_pgm/src/ZmqPGMWsaError.cc
    ?? arc/zmq/009_pgm_build_config/
    ✓ • 0ms

## Assistant

`zpkt` uses `if_nametoindex` for device names, and `zquic` uses `ZiIP` and `ZiSockAddr` for addresses. I’ll use those directly. That removes the private `PGM_NETDB` and `/etc/networks` alias lookup. Device names, numeric addresses, and DNS hostnames will remain supported.

## Activity

    $ cat zmq_pgm/src/ZmqPGMGetIfAddrs_.hh | head -35; sed -n '200,279p' zmq_pgm/src/ZmqPGMIF.cc; rg 'PGM_NETDB|getnetbyname|ZmqPGMMem|ifNametoindex|GetIfAddrs' zmq_pgm -g'!**/ext/**' --files-with-matches; rg -n '^[^/].*\baddr\b|addresses' zmq_pgm/src/ZmqPGMIF.cc | grep -E '^(89|9[0-9]|10[0-9]|11[0-2])'
    /* vim:ts=8:sts=8:sw=4:noai:noexpandtab
     *
     * portable getifaddrs
     *
     * Copyright (c) 2006-2010 Miru Limited.
     *
     * This library is free software; you can redistribute it and/or
     * modify it under the terms of the GNU Lesser General Public
     * License as published by the Free Software Foundation; either
     * version 2.1 of the License, or (at your option) any later version.
     *
     * This library is distributed in the hope that it will be useful,
     * but WITHOUT ANY WARRANTY; without even the implied warranty of
     * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
     * Lesser General Public License for more details.
     *
     * You should have received a copy of the GNU Lesser General Public
     * License along with this library; if not, write to the Free Software
     * Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
     */
    
    #ifndef ZmqPGMGetIfAddrs__HH
    #define ZmqPGMGetIfAddrs__HH
    
    #if !defined (ZmqPGMFramework_Inside) && !defined (ZmqPGM_COMPILATION)
    #    error "Only <ZmqPGMFramework_.hh> can be included directly."
    #endif
    
    
    #ifndef _WIN32
    #    include <sys/types.h>
    #    include <sys/socket.h>
    #    include <net/if.h>
    #else
    #    include <ws2tcpip.h>
            else strcat (send_addrs, ", { ");
            strcat (send_addrs, gsrToString (&addr->sendGroups[i], gsr, sizeof (gsr)));
            strcat (send_addrs, " }");
        }
        snprintfS (text, len, _TRUNCATE,
          "ai_family = \"%s\", recvGroups = [%s], sendGroups = [%s]",
            familyString (addr->ai_family), recv_addrs, send_addrs);
        return text;
    }
    
    /* dump all interfaces to console.
     *
     * note that interface indexes are only in regard to the link layer and hence
     * no 1-1 mapping between adapter name to index back to address.
     */
    
    void
    printInterfaces (void)
    {
        struct IfAddrs *ifap, *ifa;
        struct AddrInfo* res = NULL;
    
        if (!getIfAddrs (&ifap, NULL))
            return;
    
        ZmqPGM_INFO (ZmqPGM_TR("IP Configuration"));
    
        for (ifa = ifap; ifa; ifa = ifa->ifa_next)
        {
    /* no address */
            if (NULL == ifa->ifa_addr ||
                 (ifa->ifa_addr->sa_family != AF_INET &&
                  ifa->ifa_addr->sa_family != AF_INET6) )
            {
                continue;
            }
    
    /* interface index */
            const unsigned int idx = NULL == ifa->ifa_addr ? 0 :
              ifNametoindex (ifa->ifa_addr->sa_family, ifa->ifa_name);
    
    /* decode flags */
            char flags[1024];
            ZmqPGM_INFO (ZmqPGM_TR("%s: index=%u flags=%u<%s>"),
                ifa->ifa_name ? ifa->ifa_name : "(null)",
                idx,
                ifa->ifa_flags, ifa_flags_to_string (ifa->ifa_flags, flags));
    
            char addr[INET6_ADDRSTRLEN];
            getnameinfo (ifa->ifa_addr, sockaddrLen (ifa->ifa_addr),
                     addr, sizeof (addr),
                     NULL, 0,
                     NI_NUMERICHOST);
    
            if (AF_INET6 == ifa->ifa_addr->sa_family) {
                ZmqPGM_INFO (ZmqPGM_TR("\tinet6 %s prefixlen %u scopeid 0x%x"),
                    addr,
                    (unsigned)sockaddrPrefixlen (ifa->ifa_netmask),
                    (unsigned)sockaddrScopeId (ifa->ifa_addr));
            } else {
                char netmask[INET_ADDRSTRLEN];
                getnameinfo (ifa->ifa_netmask, sockaddrLen (ifa->ifa_netmask),
                         netmask, sizeof (netmask),
                         NULL, 0,
                         NI_NUMERICHOST);
                ZmqPGM_INFO (ZmqPGM_TR("\tinet %s netmask %s"),
                    addr,
                    netmask);
            }
        }
    
        freeifaddrs (ifap);
    
    /* discover default network parameter */
        if (getAddrInfo ("", NULL, &res, NULL))
        {
            char network[INET6_ADDRSTRLEN], group[INET6_ADDRSTRLEN];
            struct sockaddr_storage ifaddr;
            struct sockaddr* addr = (struct sockaddr*)&res->recvGroups[0].gsr_group;
            getMulticastEnabledNodeAddr (addr->sa_family, (struct sockaddr*)&ifaddr,
    zmq_pgm/PROVENANCE.md
    zmq_pgm/src/ZmqPGMEngine.cc
    zmq_pgm/src/ZmqPGMGetIfAddrs_.hh
    zmq_pgm/src/ZmqPGMMem_.hh
    zmq_pgm/src/ZmqPGMMem.cc
    zmq_pgm/src/ZmqPGMGetNetByName_.hh
    zmq_pgm/src/ZmqPGMFramework_.hh
    zmq_pgm/src/ZmqPGMIndexToAddr.cc
    zmq_pgm/src/ZmqPGMIF.cc
    zmq_pgm/src/ZmqPGMGetNetByName.cc
    zmq_pgm/src/ZmqPGMPacketBuf.hh
    zmq_pgm/src/ZmqPGMNameToIndex_.hh
    zmq_pgm/src/ZmqPGMMem.hh
    zmq_pgm/src/ZmqPGMNameToIndex.cc
    zmq_pgm/src/CMakeLists.txt
    900:                  (const struct sockaddr*)&addr[i]))
    1080:/* one of many addresses, leave address undetermined. */
    1118: * reserved addresses may flag warnings:
    ✓ • 0ms

## Activity

    $ cd zmq_pgm/src
        python3 - <<'PY'
        from pathlib import Path
        import re
        def cut(s,a,b,t=''):
         i=s.index(a);return s[:i]+t+s[s.index(b,i):]
        for p in Path('.').glob('ZmqPGM*'):
         if p.stem in ['ZmqPGM'+x for x in ['Mem','Mem_','NameToIndex','NameToIndex_','GetNetByName','GetNetByName_']]:
          p.unlink();continue
         s=p.read_text();o=s
         s=re.sub(r'#include "ZmqPGM(Mem_?|NameToIndex_|GetNetByName_)\.hh"\n','',s)
         s=re.sub(r'\tmem(Init|Shutdown)\(\);\n\n?', '',s)
         s=re.sub(r'\tif \(ZuUnlikely\(memGcFriendly\)\) \{\n.*?\n\t\}\n','' if p.suffix=='.hh' else '\tslots[slotIndex(skb->sequence)].packet = nullptr;\n',s,flags=re.S)
         s=s.replace('\tif (ZuUnlikely(memGcFriendly))\n\t\tmemset (buf, 0, tpdu_length);\n','')
         s=re.sub(r'#ifdef USE_MALLOC_MATRIX\n.*?\n#else\n(.*?)#endif',r'\1',s,flags=re.S)
         s=s.replace('#ifdef USE_MALLOC_MATRIX\n\tmemFree (V);\n#endif\n\n','')
         if p.name=='ZmqPGMSecurity_.hh':
          s=cut(s,'/* Security-only APIs */','} // namespace')
         if p.name=='ZmqPGMGetIfAddrs_.hh':
          s=cut(s,'#ifndef _WIN32','} // namespace','''#include <ifaddrs.h>
        #include <net/if.h>
        #include "ZmqPGMError.hh"
        
        namespace Zmq::PGMImpl {
        
        bool getIfAddrs(ifaddrs **, Error **);
        
        ''')
         if p.name=='ZmqPGMGetIfAddrs.cc':
          s=s[:s.index('#include <errno.h>')]+'''#include <errno.h>
        #include "ZmqPGMI18n_.hh"
        #include "ZmqPGMFramework_.hh"
        
        namespace Zmq::PGMImpl {
        
        bool getIfAddrs(ifaddrs **list, Error **error)
        {
          if (!getifaddrs(list)) return true;
          int code = errno;
          char buf[1024];
          setError(error, ZmqPGM_ERROR_DOMAIN_IF, errorFromErrno(code),
            ZmqPGM_TR("getifaddrs failed: %s"), strerrorS(buf, sizeof(buf), code));
          return false;
        }
        
        } // namespace Zmq::PGMImpl
        '''
          s=cut(s,' * A portable',' * Copyright',' * Linux network interface enumeration.\n *\n')
         if p.name=='ZmqPGMGetNodeAddr_.hh':
          s=cut(s,' bool getnodeaddr',' bool getMulticast')
         if p.name=='ZmqPGMGetNodeAddr.cc':
          s=s[:s.index('#include <errno.h>')]+'''#include "ZmqPGMI18n_.hh"
        #include "ZmqPGMFramework_.hh"
        
        namespace Zmq::PGMImpl {
        
        bool getMulticastEnabledNodeAddr(
          sa_family_t family, sockaddr *addr, socklen_t size, Error **error)
        {
          ifaddrs *list;
          if (!getIfAddrs(&list, error)) return false;
          const sockaddr *selected = nullptr;
          for (auto i = list; i; i = i->ifa_next) {
            auto ip = i->ifa_addr;
            if (!ip || !(i->ifa_flags & IFF_UP) || !(i->ifa_flags & IFF_MULTICAST) ||
                (i->ifa_flags & IFF_LOOPBACK)) continue;
            if (ip->sa_family != AF_INET && ip->sa_family != AF_INET6) continue;
            if (family != AF_UNSPEC && family != ip->sa_family) continue;
            if (sockaddrLen(ip) > size) continue;
            if (ip->sa_family == AF_INET6 &&
                IN6_IS_ADDR_LINKLOCAL(&reinterpret_cast<sockaddr_in6 *>(ip)->sin6_addr)) {
              if (!selected) selected = ip;
              continue;
            }
            selected = ip;
            break;
          }
          bool found = selected;
          if (found) memcpy(addr, selected, sockaddrLen(selected));
          freeifaddrs(list);
          if (!found)
            setError(error, ZmqPGM_ERROR_DOMAIN_IF, ZmqPGM_ERROR_NODEV,
              ZmqPGM_TR("No multicast-capable interface for the requested address family"));
          return found;
        }
        
        } // namespace Zmq::PGMImpl
        '''
         s=s.replace('struct IfAddrs ', 'struct ifaddrs ')
         s=re.sub(r'ifNametoindex \([^,]+, ifa->ifa_name\)', 'if_nametoindex(ifa->ifa_name)',s)
         if p.name=='ZmqPGMIF.cc':
          s=s.replace('#include <zof/ZuTokenizer.hh>','#include <zof/ZiIP.hh>\n#include <zof/ZuTokenizer.hh>')
          s=cut(s,'/* Network name into network address','/* iterate through interface list','''  if (!check_addr) {
            check_ifname = if_nametoindex(ifname) != 0;
            if (!check_ifname) {
              ZiIP ip;
              if (ip.resolve(ifname) != Zi::OK || ip.multicast() ||
                  (family == AF_INET && !ip.v4()) || (family == AF_INET6 && !ip.v6())) {
                setError(error, ZmqPGM_ERROR_DOMAIN_IF,
                  ip.multicast() ? ZmqPGM_ERROR_XDEV : ZmqPGM_ERROR_NODEV,
                  ZmqPGM_TR("Invalid interface or host %s"), ifname);
                return false;
              }
              ZiSockAddr host{ip, 0};
              memcpy(addr, host.sa(), host.len());
              check_addr = true;
            }
          }
        
        ''')
          s=cut(s,'/* strip any square brackets for early IPv6','/* parse an interface entity','''  ZuCSpan text{group, strlen(group)};
          ZiIP ip;
          if (text.length() > 2 && text[0] == '[' && text[text.length() - 1] == ']') {
            ZiIP::parse(ip, ZuCSpan{text.data() + 1, text.length() - 2});
          } else {
            ip.resolve(group);
          }
          if (!ip.multicast() || (family == AF_INET && !ip.v4()) ||
              (family == AF_INET6 && !ip.v6())) {
            setError(error, ZmqPGM_ERROR_DOMAIN_IF, ZmqPGM_ERROR_INVAL,
              ZmqPGM_TR("Invalid multicast group %s"), group);
            return false;
          }
          ZiSockAddr endpoint{ip, 0};
          memcpy(addr, endpoint.sa(), endpoint.len());
          return true;
        }
        
        ''')
          s=s.replace('\tZtArray<sockaddr_storage, ZtArrayHeapID<"Zmq.PGM.IfAddr">> addresses;\n','')
          s=s.replace('unsigned addr_cnt = 1, interface_matches','unsigned interface_matches')
          s=s.replace('\t\t\tfor (unsigned i = 0; i < addr_cnt; i++)\n','').replace('&addr[i]', 'addr')
          s=s.replace('if (check_inet_network &&','if (check_inet_network && ifa->ifa_netmask &&').replace('if (check_inet6_network &&','if (check_inet6_network && ifa->ifa_netmask &&')
          s=s.replace('/* no address */\n\t\tif (NULL == ifa->ifa_addr ||','/* no address */\n\t\tif (!ifa->ifa_netmask || NULL == ifa->ifa_addr ||')
         if s!=o:p.write_text(s)
        p=Path('CMakeLists.txt');s=p.read_text()
        s=re.sub(r'^  ZmqPGM(Mem|GetNetByName|NameToIndex)\.cc\n|^include\(Check(IncludeFileCXX|CXXSymbolExists)\)\n|^check_(include_file_cxx|cxx_symbol_exists).*\n','',s,flags=re.M)
        s=cut(s,'foreach(feature','set_target_properties','''if(STRERROR_R_CHAR_P)
          target_compile_definitions(ZmqPGM PRIVATE STRERROR_R_CHAR_P)
        endif()
        
        ''')
        p.write_text(s)
        PY
        git diff --stat | tail -5; rg 'memGcFriendly|memAlloc|ZmqPGMMem|dupString|memFree|ifNametoindex|USE_MALLOC_MATRIX|GetNetByName|HAVE_GETNETENT'
     zmq_pgm/src/ZmqPGMTimer.cc         |    3 -
     zmq_pgm/src/ZmqPGMTxWindow.cc      |    8 +-
     zmq_pgm/src/ZmqPGMVersion.cc       |    3 -
     zmq_pgm/src/ZmqPGMWsaError.cc      |    3 -
     48 files changed, 93 insertions(+), 3252 deletions(-)
    ✗ (1) • 0ms

## User

factor out `if_nametoindex` into a new `ZiIf.{hh,cc}` in `zi/src`; support Linux and Windows; have `zpkt` and `zmq_pgm` use it

## Assistant

I’ll add `ZiIf` in `zi/src`, route both modules through it, and check the Linux and Windows build paths.

## Activity

    $ rg 'if_nametoindex|ifNametoindex|ifNameToIndex|if_indextoname' zpkt zmq_pgm/src zi/src -g '!**/ext/**'; head -105 zi/src/CMakeLists.txt; head -65 zpkt/src/{ZpktNif,ZpktIngress}.cc; sed -n '87,119p' zpkt/src/ZpktIngress.cc; head -65 zi/src/ZiIP.cc; head -64 zi/src/ZiIP.hh; head -80 zi/src/ZiLib.hh; rg -n 'Z::i|Z::m' zpkt/src/CMakeLists.txt; rg -n 'Z_.*pkt ' cmake/ZComponents.cmake | head; ls zi/test/*README*; head -35 zi/test/CMakeLists.txt; ls build | grep -Ei 'win|mingw'; which x86_64-w64-mingw32-g++ || true; tail -10 /tmp/pgm-memory-build.log
    zmq_pgm/src/ZmqPGMIndexToAddr.cc:        const unsigned i = if_nametoindex(ifa->ifa_name);
    zmq_pgm/src/ZmqPGMIF.cc:          if_nametoindex(ifa->ifa_name);
    zmq_pgm/src/ZmqPGMIF.cc: * We could use if_nametoindex() but we might as well check that the interface is
    zmq_pgm/src/ZmqPGMIF.cc:    check_ifname = if_nametoindex(ifname) != 0;
    zmq_pgm/src/ZmqPGMIF.cc:        const unsigned ifindex = if_nametoindex(ifa->ifa_name);
    zpkt/itest/zpktmlx_test.cc:    m_address.sll_ifindex = int(if_nametoindex(interface));
    zmq_pgm/src/ZmqPGMIndexToName.cc:/* Vista+ implements if_indextoname for IPv6 */
    zmq_pgm/src/ZmqPGMIndexToName.cc:    return if_indextoname (ifindex, ifname);
    zpkt/itest/zpktfixture.hh:    if (!if_indextoname(params.ifindex, name))
    zpkt/itest/zpktdkfixture.cc:    if (entry.mac && !if_nametoindex(entry.name)) {
    zpkt/itest/zpktlooptest.cc:  auto beforeA = if_nametoindex("zpktp0"), beforeB = if_nametoindex("zpktp1");
    zpkt/itest/zpktlooptest.cc:    ZuCheckRT(if_nametoindex("zpktp0") == beforeA && if_nametoindex("zpktp1") == beforeB,
    zpkt/itest/zpktsf_test.cc:    m_address.sll_ifindex = int(if_nametoindex(interface));
    zpkt/itest/zpktdkpackettest.cc:  flowIndex = if_nametoindex("net_ring_packet");
    zpkt/itest/zpktpackettest.cc:  if_indextoname(ifindex, localName);
    zpkt/itest/zpktpackettest.cc:  if_indextoname(peer, remoteName);
    zpkt/itest/zpktniftest.cc:  ZmAssert_(if_indextoname(index, text));
    zpkt/src/ZpktNif.cc:  auto index = if_nametoindex(text);
    zpkt/src/ZpktIngress.cc:  return if_nametoindex(device) == ifindex ? 0 : ENODEV;
    zpkt/src/ZpktIngress.cc:  if (!if_indextoname(ifindex, device)) return -errno;
    if(WIN32)
      set(z_io_libs ws2_32 wsock32 dnsapi advapi32)
    else()
      set(z_io_libs ${CMAKE_DL_LIBS})
    endif()
    set(z_io_pc_libs ${z_io_libs})
    list(TRANSFORM z_io_pc_libs PREPEND -l)
    z_add_library(Zi
      EXPORTS Zi_EXPORTS
      PC_REQUIRES libcares
      PC_LIBS ${z_io_pc_libs}
      SOURCES
        ZiLib.cc
        ZiPlatform.cc
        ZiDir.cc
        ZiFile.cc
        ZiGlob.cc
        ZiIOContext.hh
        ZiIP.cc
        ZiMxParams.cc
        ZiThreadParams.cc
        ZiRingParams.cc
        ZiStackParams.cc
        ZiModule.cc
        ZiMultiplex.cc
        ZiProgram.cc
        ZiRing.cc
        ZiLog.cc
        ZiEventLoop.cc
        ZiDaemon.cc
        ZiPIDFile.cc
        ZiResolver.cc
        ZtcHub.cc
        ZtcLink.cc
        ZtcPool.cc
      HEADERS
        ZiLib.hh
        ZiPlatform.hh
        ZiDir.hh
        ZiFile.hh
        ZiGlob.hh
        ZiIP.hh
        ZiModule.hh
        ZiMultiplex.hh
        ZiMxParams.hh
        ZiMxConfig.hh
        ZiProgram.hh
        ZiRing.hh
        ZiRingParams.hh
        ZiStackParams.hh
        ZiThreadParams.hh
        ZiDaemon.hh
        ZiPIDFile.hh
        ZiIOBuf.hh
        ZiIOContext.hh
        ZiRx.hh
        ZiTx.hh
        ZiLog.hh
        ZiAssert.hh
        ZiCSV.hh
        ZiTxStream.hh
        ZiFileTxStream.hh
        ZiRxStream.hh
        ZiEventLoop.hh
        ZiResolver.hh
        ZiHeapTune.hh
        ZiHashTune.hh
        ZtcHub.hh
        ZtcLink.hh
        ZtcMx.hh
        ZtcPool.hh
      PRIVATE_HEADERS
        ZiMxEpoll.hh
        ZiMxIOCP.hh
    )
    if(WIN32)
      target_sources(Zi PRIVATE ZiMxIOCP.cc)
    else()
      target_sources(Zi PRIVATE ZiMxEpoll.cc)
    endif()
    target_link_libraries(Zi PUBLIC PkgConfig::ZCAres ${z_io_libs})
    ==> zpkt/src/ZpktNif.cc <==
    //  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
    //  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2
    
    // (c) Copyright 2026 Huw Rogers
    // This code is licensed by the MIT license (see LICENSE for details)
    
    #include <errno.h>
    #include <string.h>
    #include <unistd.h>
    #include <sys/socket.h>
    #include <net/if.h>
    #include <linux/if_link.h>
    #include <linux/if_arp.h>
    
    #include <zof/ZuString.hh>
    #include <zof/ZpktNif.hh>
    
    namespace Zpkt {
    
    template <ZuString Operation>
    static ZeException failed(ZeError error)
    {
      return ZeEXCEPT(Error, "Zpkt", ([error](auto &out) {
        out << Operation << ": " << error;
      }));
    }
    
    static ZeException malformed(ZeError *native)
    {
      ZeError error{EPROTO};
      if (native) *native = error;
      return failed<"malformed or incomplete rtnetlink link response">(error);
    }
    
    static ZuUnion<NifInfo, ZeException> parseLink(const nlmsghdr *header, ZeError *native)
    {
      if (header->nlmsg_len < NLMSG_LENGTH(sizeof(ifinfomsg))) return malformed(native);
      auto info = static_cast<const ifinfomsg *>(NLMSG_DATA(header));
      if (info->ifi_type != ARPHRD_ETHER) {
        ZeError error{EAFNOSUPPORT};
        if (native) *native = error;
        return failed<"packet interface must provide Ethernet framing">(error);
      }
      NifInfo state;
      state.ifindex = info->ifi_index;
      bool mac = false;
      int length = IFLA_PAYLOAD(header);
      auto attr = IFLA_RTA(info);
      for (; RTA_OK(attr, length); attr = RTA_NEXT(attr, length)) {
        auto type = attr->rta_type & NLA_TYPE_MASK;
        auto value = static_cast<const uint8_t *>(RTA_DATA(attr));
        auto size = RTA_PAYLOAD(attr);
        switch (type) {
          case IFLA_MTU:
          case IFLA_NUM_RX_QUEUES:
        if (size != 4) return malformed(native);
        memcpy(type == IFLA_MTU ? &state.mtu : &state.rxQueues, value, 4);
        break;
          case IFLA_ADDRESS:
        if (size != 6) return malformed(native);
        memcpy(state.mac, value, 6);
        mac = true;
        break;
        }
      }
    
    ==> zpkt/src/ZpktIngress.cc <==
    //  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
    //  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2
    
    // (c) Copyright 2026 Huw Rogers
    // This code is licensed by the MIT license (see LICENSE for details)
    
    #include <arpa/inet.h>
    #include <errno.h>
    #include <limits.h>
    #include <net/if.h>
    #include <linux/netfilter.h>
    #include <linux/netfilter/nf_tables.h>
    #include <linux/netfilter/nfnetlink.h>
    #include <linux/netlink.h>
    #include <string.h>
    #include <unistd.h>
    
    #include <zof/ZuBox.hh>
    #include <zof/ZuID.hh>
    
    #include <zof/ZmAssert.hh>
    #include <zof/ZpktNif.hh>
    
    namespace Zpkt {
    
    struct NftBatch {
      alignas(nlmsghdr) uint8_t data[512]{};
      unsigned length = 0;
      nlmsghdr *msg = nullptr;
    
      void message(uint16_t type, uint16_t flags, unsigned seq, bool marker = false) {
        ZmAssert_(length + NLMSG_SPACE(sizeof(nfgenmsg)) <= sizeof(data));
        msg = reinterpret_cast<nlmsghdr *>(&data[length]);
        msg->nlmsg_type = type;
        msg->nlmsg_flags = NLM_F_REQUEST | flags;
        msg->nlmsg_seq = seq;
        msg->nlmsg_len = NLMSG_LENGTH(sizeof(nfgenmsg));
        auto gen = static_cast<nfgenmsg *>(NLMSG_DATA(msg));
        gen->nfgen_family = marker ? AF_UNSPEC : NFPROTO_NETDEV;
        gen->version = NFNETLINK_V0;
        gen->res_id = marker ? htons(NFNL_SUBSYS_NFTABLES) : 0;
        length += NLMSG_ALIGN(msg->nlmsg_len);
      }
    
      nlattr *attr(unsigned type, const void *value, unsigned size) {
        unsigned extent = NLA_ALIGN(NLA_HDRLEN + size);
        ZmAssert_(length + extent <= sizeof(data));
        auto a = reinterpret_cast<nlattr *>(&data[length]);
        a->nla_type = type;
        a->nla_len = NLA_HDRLEN + size;
        if (size) memcpy(&data[length + NLA_HDRLEN], value, size);
        msg->nlmsg_len += extent;
        length += extent;
        return a;
      }
      void number(unsigned type, uint32_t value) {
        value = htonl(value);
        attr(type, &value, sizeof(value));
      }
      void string(unsigned type, const char *value) {
        attr(type, value, strlen(value) + 1);
      }
    };
    
    static int install(int fd, unsigned ifindex, const char *device)
      batch.string(NFTA_HOOK_DEV, device);
      hook->nla_len = batch.length - offset;
      batch.message(NFNL_MSG_BATCH_END, 0, 4, true);
    
      timeval timeout{2, 0};
      if (setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) < 0)
        return errno;
      sockaddr_nl kernel{};
      kernel.nl_family = AF_NETLINK;
      if (sendto(fd, batch.data, batch.length, 0,
          reinterpret_cast<sockaddr *>(&kernel), sizeof(kernel)) < 0) return errno;
    
      // nfnetlink sends errors before the requested chain ACK after commit/abort.
      // A private unicast socket has no other requests or multicast subscriptions.
      struct { nlmsghdr header; nlmsgerr ack; } reply;
      socklen_t addrLen = sizeof(kernel);
      ssize_t n;
      do {
        n = recvfrom(fd, &reply, sizeof(reply), 0,
          reinterpret_cast<sockaddr *>(&kernel), &addrLen);
      } while (n < 0 && errno == EINTR);
      if (n < 0) return errno;
      if (n < int(sizeof(reply)) || addrLen != sizeof(kernel) || kernel.nl_pid ||
          reply.header.nlmsg_len < sizeof(reply) || reply.header.nlmsg_type != NLMSG_ERROR)
        return EPROTO;
      if (reply.ack.error) return -reply.ack.error;
      if (reply.header.nlmsg_seq != 3) return EPROTO;
      return if_nametoindex(device) == ifindex ? 0 : ENODEV;
    }
    
    int nifClaimIngress(unsigned ifindex)
    {
      char device[IF_NAMESIZE];
    //  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
    //  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2
    
    // (c) Copyright 2024 Huw Rogers
    // This code is licensed by the MIT license (see LICENSE for details)
    
    // IP address
    
    #include <zof/ZiIP.hh>
    
    #include <string.h>
    
    #include <zof/Zu_aton.hh>
    #include <zof/ZuUTF.hh>
    
    #include <zof/ZiResolver.hh>
    
    ZtEnumImplNS(ZiIPType);
    
    static bool pton4_(
      const char *ptr, const char *end, unsigned octet,
      uint32_t value, in_addr &addr)
    {
      for (;;) {
        unsigned n;
        unsigned avail = unsigned(end - ptr);
        if (avail > 3) avail = 3;
        unsigned i = Zu_atou(n, ptr, avail);
        if (!i || (i > 1 && *ptr == '0') || n > 255)
          return false;
        ptr += i;
        value = (value << 8) | n;
        if (++octet == 4) break;
        if (ptr == end || *ptr++ != '.') return false;
      }
      if (ptr != end) return false;
      addr.s_addr = htonl(value);
      return true;
    }
    
    static bool pton4(ZuCSpan host, in_addr &addr)
    {
      if (!host) return false;
      const unsigned hostLen = host.length();
      auto ptr = &host[0];
      return pton4_(ptr, ptr + hostLen, 0, 0, addr);
    }
    
    static bool pton6(ZuCSpan host, in6_addr &addr)
    {
      if (!host) return false;
      const unsigned hostLen = host.length();
      auto ptr = &host[0];
      const auto end = ptr + hostLen;
      memset(&addr, 0, sizeof(addr));
      unsigned group = 0;
      int compressed = -1;
    
      if (*ptr == ':') {
        if (hostLen < 2 || ptr[1] != ':') return false;
        compressed = 0;
        ptr += 2;
        if (ptr == end) return true;
      }
    
    //  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
    //  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2
    
    // (c) Copyright 2024 Huw Rogers
    // This code is licensed by the MIT license (see LICENSE for details)
    
    // IP address
    
    #ifndef ZiIP_HH
    #define ZiIP_HH
    
    #ifndef ZiLib_HH
    #include <zof/ZiLib.hh>
    #endif
    
    #include <zof/ZuTraits.hh>
    #include <zof/ZuByteSwap.hh>
    #include <zof/ZuCmp.hh>
    #include <zof/ZuHash.hh>
    #include <zof/ZuSpan.hh>
    #include <zof/ZuUnion.hh>
    #include <zof/ZuPrint.hh>
    
    #include <zof/ZmFn.hh>
    #include <zof/ZtEnum.hh>
    
    #include <zof/ZePlatform.hh>
    
    #include <zof/ZiPlatform.hh>
    
    class ZiIP;
    
    ZtEnumNS(ZiAPI, ZiIPType, int8_t, Null, V4, V6);
    
    class ZiAPI ZiIP {
    public:
      using Hostname = Zi::Hostname;
      using Addr = ZuUnion<void, in_addr, in6_addr>;
      enum {
        Null = Addr::Index<void>{},
        V4 = Addr::Index<in_addr>{},
        V6 = Addr::Index<in6_addr>{}
      };
      ZuAssert(Null == ZiIPType::Null);
      ZuAssert(V4 == ZiIPType::V4);
      ZuAssert(V6 == ZiIPType::V6);
    
      ZiIP() = default;
    
      ZiIP(const ZiIP &a) = default;
      ZiIP &operator =(const ZiIP &a) {
        m_addr = a.m_addr;
        return *this;
      }
    
      explicit ZiIP(const struct in_addr &ia) { m_addr.p<V4>(ia); }
      ZiIP &operator =(const struct in_addr &ia) {
        m_addr.p<V4>(ia);
        return *this;
      }
    
      explicit ZiIP(const struct in6_addr &ia) { m_addr.p<V6>(ia); }
      ZiIP &operator =(const struct in6_addr &ia) {
        m_addr.p<V6>(ia);
    //  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
    //  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2
    
    // (c) Copyright 2024 Huw Rogers
    // This code is licensed by the MIT license (see LICENSE for details)
    
    // Z I/O library main header
    
    #ifndef ZiLib_HH
    #define ZiLib_HH
    
    #include <zof/ZuLib.hh>
    
    #ifdef _WIN32
    
    #ifdef Zi_EXPORTS
    #define ZiAPI ZuExport_API
    #define ZiExplicit ZuExport_Explicit
    #else
    #define ZiAPI ZuImport_API
    #define ZiExplicit ZuImport_Explicit
    #endif
    #define ZiExtern extern ZiAPI
    
    #else
    
    #define ZiAPI ZuExport_API
    #define ZiExplicit ZuExport_Explicit
    #define ZiExtern extern ZiAPI
    
    #endif
    
    #include <zof/ZuIOResult.hh>
    
    namespace Zi {
      using namespace Zu::IO;
    };
    
    #ifndef _WIN32
    #define ZiENOMEM ENOMEM
    #define ZiENOENT ENOENT
    #define ZiEINVAL EINVAL
    #define ZiEOPNOTSUPP EOPNOTSUPP
    #define ZiENOTCONN ENOTCONN
    #define ZiECONNRESET ECONNRESET
    #define ZiECONNREFUSED ECONNREFUSED
    #define ZiENOBUFS ENOBUFS
    #define ZiEADDRINUSE EADDRINUSE
    #else
    #define ZiENOMEM ERROR_NOT_ENOUGH_MEMORY
    #define ZiENOENT ERROR_FILE_NOT_FOUND
    #define ZiEINVAL WSAEINVAL
    #define ZiEOPNOTSUPP WSAEOPNOTSUPP
    #define ZiENOTCONN WSAEDISCON
    #define ZiECONNRESET WSAECONNRESET
    #define ZiECONNREFUSED WSAECONNREFUSED
    #define ZiENOBUFS WSAENOBUFS
    #define ZiEADDRINUSE WSAEADDRINUSE
    #endif
    
    #endif /* ZiLib_HH */
    10:set(Z_BUNDLE_packet pkt pkt_afp pkt_xdp utcp)
    15:set(Z_LINUX_COMPONENTS mq mq_pgm dbus pkt pkt_afp pkt_xdp pkt_dpdk pkt_sf pkt_mlx utcp)
    111:set(Z_PUBLIC_pkt i)
    zi/test/README
    zi/test/README.md
    z_require_zi_test_support()
    
    z_add_unit_tests(LIBRARIES ZiTest TESTS
      ZiFileTest ZiFileAgeTest ZiGlobTest ZiRingTest ZiRingTest2 ZiIOBufTest ZiEventLoopTest
      ZiDirTest ZiIPTest ZiModuleTest ZiPlatformTest ZiIOContextTest ZiCSVTest ZiRxTest ZiTxTest
      ZiTxStreamTest ZiRxStreamTest ZiLogTest ZiMxLoopTest ZiDaemonTest ZiPIDFileTest
      ZiResolverTest)
    
    if(WIN32)
      z_add_unit_tests(LIBRARIES ZiTest TESTS ZiMxStopTest)
      z_set_tap_properties(ZiMxStopTest PROPERTIES TIMEOUT 30)
    endif()
    /usr/bin/x86_64-w64-mingw32-g++
          |       ^
    /home/ubuntu/src/z/zmq_pgm/src/ZmqPGMIF.cc:885:8: error: no matching member function for call to 'resolve'
      885 |     ip.resolve(group);
          |     ~~~^~~~~~~
    /home/ubuntu/src/z/build/mq/include/zof/ZiIP.hh:267:7: note: candidate template ignored: substitution failure [with S = const char *__restrict &]: no type named 'T' in 'ZuIfT_<false, int>'
      267 |   int resolve(S &&s, ZeError *e = 0) {
          |       ^
    2 errors generated.
    [13/40] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMIndexToName.cc.o
    [14/40] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMInetLnaOf.cc.o
    ✓ • 0ms

## Activity

    $ export ZPROVE_JS="$PWD/deps/pnpm/zverify/pnpm-274853ba902d433fd557/node_modules/zprove/bin/zprove.js"; cmake --build build/mq --target zmq_pgm-unit-tests -j6 > /tmp/pgm-memory-build.log 2>&1; status=$?; tail -18 /tmp/pgm-memory-build.log; exit $status
      572 |       if (ip.resolve(ifname) != Zi::OK || ip.multicast() ||
          |           ~~~^~~~~~~
    /home/ubuntu/src/z/build/mq/include/zof/ZiIP.hh:267:7: note: candidate template ignored: substitution failure [with S = const char *__restrict &]: no type named 'T' in 'ZuIfT_<false, int>'
      267 |   int resolve(S &&s, ZeError *e = 0) {
          |       ^
    /home/ubuntu/src/z/zmq_pgm/src/ZmqPGMIF.cc:885:8: error: no matching member function for call to 'resolve'
      885 |     ip.resolve(group);
          |     ~~~^~~~~~~
    /home/ubuntu/src/z/build/mq/include/zof/ZiIP.hh:267:7: note: candidate template ignored: substitution failure [with S = const char *__restrict &]: no type named 'T' in 'ZuIfT_<false, int>'
      267 |   int resolve(S &&s, ZeError *e = 0) {
          |       ^
    2 errors generated.
    [13/40] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMIndexToName.cc.o
    [14/40] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMInetLnaOf.cc.o
    [15/40] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMInetNetwork.cc.o
    [16/40] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMMD5.cc.o
    [17/40] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMMessages.cc.o
    ninja: build stopped: subcommand failed.
    ✗ (1) • 14.84s

## Activity

    $ rg -in 'if_nametoindex|IF_MAX_STRING_SIZE|IF_NAMESIZE' /usr/x86_64-w64-mingw32/include/{netioapi,iphlpapi,ws2tcpip,ifdef}.h; x86_64-w64-mingw32-nm /usr/x86_64-w64-mingw32/lib/libiphlpapi.a | grep if_nametoindex; head -35 zi/test/README.md; head -60 zi/test/ZiIPTest.cc; head -40 zi/src/ZiPlatform.hh; cat zpkt/test/README* 2>/dev/null | head -20; head -30 zpkt/itest/README*; head -45 docs/style.md; rg -A9 '## Windows' docs/cpp.md; rg -n 'Z_TEST_MODULES|Z_COMPONENTS' build/clang-debug/CMakeCache.txt; rg 'error:' /tmp/pgm-memory-build.log | head; cat zpkt/src/CMakeLists.txt | head -35; ls -d /tmp/*mingw* /tmp/*win* 2>/dev/null | head
    /usr/x86_64-w64-mingw32/include/netioapi.h:42:#define IF_NAMESIZE NDIS_IF_MAX_STRING_SIZE
    /usr/x86_64-w64-mingw32/include/netioapi.h:65:    WCHAR Alias[IF_MAX_STRING_SIZE + 1];
    /usr/x86_64-w64-mingw32/include/netioapi.h:66:    WCHAR Description[IF_MAX_STRING_SIZE + 1];
    /usr/x86_64-w64-mingw32/include/netioapi.h:374:  NET_IFINDEX NETIOAPI_API_ if_nametoindex (PCSTR InterfaceName);
    /usr/x86_64-w64-mingw32/include/ifdef.h:15:#define IF_MAX_STRING_SIZE 256
    /usr/x86_64-w64-mingw32/include/ifdef.h:112:    WCHAR  String[IF_MAX_STRING_SIZE + 1];
    0000000000000000 I __imp_if_nametoindex
    0000000000000000 T if_nametoindex
    # Zi unit tests
    
    `ZiTest::init("TestName")` configures ZiLog at level zero with a stderr
    sink. Tests emit TAP on stdout. Make and CTest pass the selected programs
    to `zprove`, which captures each stderr stream in its own log and retains
    eight previous generations. Direct runs inherit stderr.
    
    Tests own their fixture files and shared-memory names. Use a scoped
    `ZiTestDir` for temporary files and release all handles before closing it.
    Ring owners unlink their generated names after all peers close their mappings.
    
    `ZiIOBufTest` exercises typed allocators, pool backing, buffer growth and
    slot return using a Zi-only plugin and in-memory backing.
    
    `ZiMxLoopTest` covers IPv4 and IPv6 TCP loopback, UDP payload and TOS,
    multicast options, telemetry and scheduler wakeups. Windows verifies the
    outgoing ECN bits and IPv4-mapped reception. `ZiMxStopTest` exercises Windows
    shutdown with an outstanding accept on an idle listener.
    The TCP loopback cases compare configured and effective buffer sizes on live
    accepted and outbound sockets and check that retiring the sockets removes
    their observations. The checks use the sizes returned by the host.
    `ZiMxLoopTest`'s
    `testEndpointRxAllocators` uses different typed Rx policies for a TCP
    listener, an outbound TCP connection and a UDP endpoint on one kernel
    multiplexer. It checks that the accepted connection inherits the listener's
    allocator and each network allocator creates its typed buffer with built-in
    storage. Explicit allocation closes the allocator registry before start.
    The test checks that requests still return null while running and after
    stop, and that an existing App handle can still allocate after stop.
    The implicit path also closes the registry, including after a failed native
    start.
    
    Configure a separate build and build the Zi unit suite before running CTest.
    
    ```sh
    //  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
    //  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2
    
    // (c) Copyright 2024 Huw Rogers
    // This code is licensed by the MIT license (see LICENSE for details)
    
    #include <stdlib.h>
    
    #include <zof/ZuTestUtil.hh>
    
    #include <zof/ZmAtomic.hh>
    #include <zof/ZmThread.hh>
    
    #include <zof/ZiIP.hh>
    #include <zof/ZiResolver.hh>
    
    #include "ZiTestPorts.hh"
    
    using namespace ZuTestUtil;
    
    
    static ZiIP ip4(uint32_t n)
    {
      in_addr addr;
      addr.s_addr = htonl(n);
      return ZiIP{addr};
    }
    
    class FakeDNS {
    public:
      FakeDNS()
      {
        m_socket = ::socket(AF_INET, SOCK_DGRAM, 0);
        if (Zi::nullSocket(m_socket)) return;
    
        timeval tv{0, 100000};
        ::setsockopt(m_socket, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    
        sockaddr_in addr;
        memset(&addr, 0, sizeof(addr));
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        addr.sin_port = htons(ZiTestPort::IP);
        if (::bind(
        m_socket, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) != 0)
          return;
    
        socklen_t len = sizeof(addr);
        if (::getsockname(
        m_socket, reinterpret_cast<sockaddr *>(&addr), &len) != 0)
          return;
        m_port = ntohs(addr.sin_port);
    
        m_thread = ZmThread{[this]() { run(); }};
        m_ok = true;
      }
    
      ~FakeDNS()
      {
        m_stopping.store_(1);
    //  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
    //  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2
    
    // (c) Copyright 2024 Huw Rogers
    // This code is licensed by the MIT license (see LICENSE for details)
    
    // platform-specific I/O primitives
    
    #ifndef ZiPlatform_HH
    #define ZiPlatform_HH
    
    #ifndef ZiLib_HH
    #include <zof/ZiLib.hh>
    #endif
    
    #ifndef _WIN32
    
    #include <sys/mman.h>
    #include <sys/types.h>
    #include <sys/stat.h>
    #include <sys/socket.h>
    
    #include <netinet/in.h>
    #include <netinet/tcp.h>
    #include <arpa/inet.h>
    
    #include <stdio.h>
    #include <errno.h>
    #include <unistd.h>
    #include <limits.h>
    #include <fcntl.h>
    #include <netdb.h>
    
    #else /* !_WIN32 */
    
    #include <winsock2.h>
    #include <ws2tcpip.h>
    #include <mswsock.h>
    
    #endif /* !_WIN32 */
    # Zpkt isolated tests
    
    Configure the `packet` bundle and select any optional backends for the run.
    Use `make -C zpkt/test test` from the repository root, or select
    `-DZ_TEST_MODULES=zpkt`, build `zpkt-unit-tests`, and run the
    `zpkt-unit` CTest label. The build graph includes the common library and the
    enabled backends. Follow the [repository rebuild guide](../../docs/rebuilding.md).
    These TAP programs need no network privileges.
    
    * `ZpktRingTest`: queried layouts, capacity, descriptor/cursor wrap, exact and partial reservations,
      cancellation and release/acquire publication between concurrent kernel peers.
    * `ZpktPoolTest`: intrusive configuration, count/size layout, independent
      reserves, exhaustion, advanced pointer return, retained mapping lifetime,
      malformed configuration, direct Zi metadata allocation/return over native slots,
      cache-line sizing with and without private Tx metadata, and contended payload-overlay recycling.
    * `ZpktAfpPoolTest`: cache-line geometry, logical extents, transactional allocation
      and rollback, and caller/submission leases with off-owner returns.
    * `ZpktAfpInstanceTest`: runs production socket admission and lifecycle with
      injected syscall results. Covers burst delivery, VLAN auxdata, wake/stop,
      qdisc policy, Tx pressure and telemetry without raw-socket privileges.
    # Zpkt integration tests
    
    For a CMake build, configure with `-DZ_COMPONENTS=packet` and
    `-DZ_ITEST_MODULES=zpkt`. Add the optional backend components to
    `Z_COMPONENTS` for the fixtures you intend to use. Build `zpkt-itest-tests`
    and select the tests with the `zpkt-itest` CTest label. The fixtures use
    the same environment controls described below. Run AF_XDP interface tests
    inside a fresh private veth namespace. For example, from the source root with
    `build/packet` as the build directory:
    
    ```sh
    cmake --build build/packet --target zpkt-itest-tests -j8
    sudo -n unshare --net bash zutcp/util/zutcpfixture.sh \
      ctest --test-dir build/packet -L '^zpkt-itest$' --output-on-failure
    ```
    
    ## AF_XDP
    
    Build the configured dependency layers, then the common library, XDP module
    and integration targets, using the shared eight-job make jobserver. The TAP programs skip privileged cases unless
    explicitly supplied fixture interfaces. Never supply an interface carrying
    traffic you need to retain: AF_XDP redirects all its traffic.
    
    * `zpktpackettest` uses `ZPKT_TEST_IFINDEX` and `ZPKT_TEST_PEER_IFINDEX`, a
      fixture-owned two-queue veth pair. An independent raw packet socket verifies
      transmitted bytes and injects raw Ethernet reception. The default
      `ZPKT_PACKET_CASE=packets` checks registration retry, activation rollback,
      idle stop, restart on the same arena, outstanding CQ completion and backing
      returned before finalization. Use `ZPKT_PACKET_CASE=sender` for
      pending-descriptor accounting and publication ordering,
    # Code layout and naming
    
    Part of the repository guidance mapped in [AGENTS.md](../AGENTS.md).
    
    ## Code style
    ### Header layout
    - Library headers must follow this skeleton (`[header]`: `ZuString`, `ZhttpQPack`; `[component]`: `Zu`, `Zhttp`):
      ```
      //  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
      //  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2
    
      // (c) Copyright [year] [author]
      // This code is licensed by the MIT license (see LICENSE for details)
    
      // [title and brief description of header]
    
      #ifndef [header]_HH
      #define [header]_HH
    
      #ifndef [component]Lib_HH
      #include <zof/[component]Lib.hh>
      #endif
    
      [lowest-level includes, e.g. system library includes]
    
      [next-lowest-level includes, e.g. Zu includes]
    
      [next-lowest-level includes, e.g. Zt includes]
    
      [same-level component includes]
    
      [body of header]
      ```
    - Headers must include all direct dependencies.
    - Headers must not include indirect dependencies unless they use related code/definitions.
    
    ### Indentation
    - Match prevailing style in `{zu,zm,zt,ze,zi}/src/*.{hh,cc}`; when these rules, editor `cino`, and local precedent disagree, code precedent wins.
    - Use hard tabs for indentation (`noet`, `ts=8`) and a 2-column logical C++ indent (`sw=2`); do not replace leading tabs with spaces.
    - Indent class/struct/function bodies, control-flow bodies, and lambda bodies one logical level.
    - Namespaces:
      - Large namespace bodies (>20 lines):
        - not indented
        - closing braces are commented with `// [namespace]`
      - Small namespace bodies (<= 20 lines):
    ## Windows
    - MSVC/Intel compatibility is a non-goal
    - Targets are gcc and clang under MinGW / MSYS2, 64bit only
    - do not use the `*W()` variant names, the build is always `wchar_t`-enabled:
      - use `GetTempPath`, not `GetTempPathW`
    360:Z_COMPONENTS:STRING=df_pq;df_arrow
    429:Z_TEST_MODULES:STRING=zdf_db;zdf_pq;zdf_arrow
    /home/ubuntu/src/z/zmq_pgm/src/ZmqPGMIF.cc:572:14: error: no matching member function for call to 'resolve'
    /home/ubuntu/src/z/zmq_pgm/src/ZmqPGMIF.cc:885:8: error: no matching member function for call to 'resolve'
    check_cxx_source_compiles([=[
      #include <linux/netfilter/nf_tables.h>
      int main() { return NFT_TABLE_F_OWNER == 0; }
    ]=] Z_HAVE_NFT_TABLE_F_OWNER)
    if(NOT Z_HAVE_NFT_TABLE_F_OWNER)
      message(FATAL_ERROR "Zpkt requires Linux nftables headers with NFT_TABLE_F_OWNER")
    endif()
    
    z_add_library(Zpkt
      EXPORTS Zpkt_EXPORTS
      SOURCES ZpktLib.cc Zpkt.cc ZpktNif.cc ZpktIngress.cc ZpktEnv.cc
      HEADERS ZpktLib.hh Zpkt.hh ZpktPlugin.hh ZpktEnv.hh
      PRIVATE_HEADERS ZpktNif.hh)
    
    function(z_add_packet_backend target)
      cmake_parse_arguments(PARSE_ARGV 1 backend "" "" "SOURCES;HEADERS")
      # Tests can link a specific backend. The installed interface is the plugin entry point.
      add_library("${target}" SHARED ${backend_SOURCES})
      set_target_properties("${target}" PROPERTIES INSTALL_RPATH "$ORIGIN")
      z_target_build_options("${target}")
      target_link_libraries("${target}" PRIVATE Zpkt)
      foreach(header IN LISTS backend_HEADERS)
        z_stage_header("${header}")
      endforeach()
      install(TARGETS "${target}" LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}"
        COMPONENT "${Z_COMPONENT}")
    endfunction()
    
    function(z_require_pkt_test_plugin)
      if(NOT TARGET ZpktTestPlugin)
        add_library(ZpktTestPlugin MODULE EXCLUDE_FROM_ALL "${PROJECT_SOURCE_DIR}/zpkt/test/ZpktTestPlugin.cc")
        z_target_build_options(ZpktTestPlugin)
        target_link_libraries(ZpktTestPlugin PRIVATE Zpkt)
        set_target_properties(ZpktTestPlugin PROPERTIES LIBRARY_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/zpkt/test/plugins")
      endif()
    /tmp/z-raw-win-headers.nebMbG
    /tmp/z-raw-win-headers.path
    ✓ • 0ms

## Activity

    $ rg -n 'if_nametoindex' zpkt/itest -C2; cat zi/test/ZiPlatformTest.cc | head -70; rg 'Z_TEST_MODULES:|Z_COMPONENTS:' build/*/CMakeCache.txt | grep -E 'pkt|mq_pgm' | head -24; head -45 /usr/x86_64-w64-mingw32/include/netioapi.h; cat /tmp/z-raw-win-headers.path; rg 'if_nametoindex|if_indextoname' zi/src; rg '^[#]|[Ii]nterface' zpkt/src/ZpktNif.hh | head -28; rg -n 'ZmqPGM_ERROR_XDEV|parse_interface\(' zmq_pgm/src/ZmqPGMIF.cc | tail -12
    zpkt/itest/zpktmlx_test.cc-123-  bool bind(const char *interface) {
    zpkt/itest/zpktmlx_test.cc-124-    m_address.sll_family = AF_PACKET;
    zpkt/itest/zpktmlx_test.cc:125:    m_address.sll_ifindex = int(if_nametoindex(interface));
    zpkt/itest/zpktmlx_test.cc-126-    m_address.sll_protocol = htons(ETH_P_ALL);
    zpkt/itest/zpktmlx_test.cc-127-    if (!m_address.sll_ifindex) return false;
    --
    zpkt/itest/zpktdkfixture.cc-123-  };
    zpkt/itest/zpktdkfixture.cc-124-  for (const auto &entry : entries) {
    zpkt/itest/zpktdkfixture.cc:125:    if (entry.mac && !if_nametoindex(entry.name)) {
    zpkt/itest/zpktdkfixture.cc-126-      auto added = ip("link", "add", entry.name, "type", "dummy");
    zpkt/itest/zpktdkfixture.cc-127-      if (added.is<ZeException>()) return added;
    --
    zpkt/itest/zpktdkpackettest.cc-169-  ZuCheckRT(setup, log_("create ethdev for hardware steering fixture"));
    zpkt/itest/zpktdkpackettest.cc-170-  if (!setup) return;
    zpkt/itest/zpktdkpackettest.cc:171:  flowIndex = if_nametoindex("net_ring_packet");
    zpkt/itest/zpktdkpackettest.cc-172-  flowDevice = info.device;
    zpkt/itest/zpktdkpackettest.cc-173-  flowPort = id;
    --
    zpkt/itest/zpktsf_test.cc-136-  bool bind(const char *interface) {
    zpkt/itest/zpktsf_test.cc-137-    m_address.sll_family = AF_PACKET;
    zpkt/itest/zpktsf_test.cc:138:    m_address.sll_ifindex = int(if_nametoindex(interface));
    zpkt/itest/zpktsf_test.cc-139-    m_address.sll_protocol = htons(ETH_P_ALL);
    zpkt/itest/zpktsf_test.cc-140-    if (!m_address.sll_ifindex) return false;
    --
    zpkt/itest/zpktlooptest.cc-59-  ZuCheckRT(!!parent, log_("private fixture artifact parent created"));
    zpkt/itest/zpktlooptest.cc-60-  if (!parent) return;
    zpkt/itest/zpktlooptest.cc:61:  auto beforeA = if_nametoindex("zpktp0"), beforeB = if_nametoindex("zpktp1");
    zpkt/itest/zpktlooptest.cc-62-  const char *modes[] = {"wait", "spin", "ll"};
    zpkt/itest/zpktlooptest.cc-63-  const char *payloads[] = {"1472", "129", "128"};
    --
    zpkt/itest/zpktlooptest.cc-75-    contains(state, "fixture_exit=0"),
    zpkt/itest/zpktlooptest.cc-76-    log_(modes[i], " separate processes verify all payloads and kernel completions"));
    zpkt/itest/zpktlooptest.cc:77:    ZuCheckRT(if_nametoindex("zpktp0") == beforeA && if_nametoindex("zpktp1") == beforeB,
    zpkt/itest/zpktlooptest.cc-78-    log_(modes[i], " namespace cleanup preserves the caller's interfaces"));
    zpkt/itest/zpktlooptest.cc-79-  }
    //  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
    //  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2
    
    // (c) Copyright 2024 Huw Rogers
    // This code is licensed by the MIT license (see LICENSE for details)
    
    #include <stdlib.h>
    
    #include <zof/ZuTestUtil.hh>
    
    #include <zof/ZiPlatform.hh>
    
    using namespace ZuTestUtil;
    
    void testUsernameHostname()
    {
      ZuTestScope(testUsernameHostname);
    
      ZeError e;
      auto u = Zi::username(&e);
      auto h = Zi::hostname(&e);
    
      ZuCheck(!!u);
      ZuCheck(!!h);
    }
    
    void testVecInit()
    {
      ZuTestScope(testVecInit);
    
      char buf[32] = {0};
      ZiVec v;
      ZiVec_init(v, buf, sizeof(buf));
      ZuCheck(ZiVec_ptr(v) == static_cast<ZiVecPtr>(buf));
      ZuCheck(static_cast<unsigned>(ZiVec_len(v)) == sizeof(buf));
    }
    
    void testNullPrimitives()
    {
      ZuTestScope(testNullPrimitives);
    
      ZuCheck(Zi::nullHandle(Zi::nullHandle()));
      ZuCheck(Zi::nullSocket(Zi::nullSocket()));
    }
    
    int main(int argc, char **argv)
    {
      parse(argc, argv);
      ZuTestMain();
      ZuTestCall(testUsernameHostname);
      ZuTestCall(testVecInit);
      ZuTestCall(testNullPrimitives);
      return 0;
    }
    build/clang-io-result-asan/CMakeCache.txt:Z_COMPONENTS:STRING=utcp;pkt_afp;pkt_xdp
    build/clang-io-result-asan/CMakeCache.txt:Z_TEST_MODULES:STRING=zpkt;zutcp
    build/mq/CMakeCache.txt:Z_COMPONENTS:STRING=mq_pgm
    build/mq/CMakeCache.txt:Z_TEST_MODULES:STRING=mq;mq_pgm;i
    build/mq-provider/CMakeCache.txt:Z_COMPONENTS:STRING=mq_pgm;utcp;pkt_afp
    build/mq-alone/CMakeCache.txt:Z_COMPONENTS:STRING=mq_pgm
    build/clang-network-audit/CMakeCache.txt:Z_COMPONENTS:STRING=zpkt;pkt_afp;pkt_xdp;pkt_dpdk;pkt_sf;pkt_mlx;zutcp;ztcp;ztls;zquic;zhttp;zws;zrest;zjrpc;zmcp;zfix
    build/clang-network-audit/CMakeCache.txt:Z_TEST_MODULES:STRING=zpkt;zutcp;ztcp;ztls;zquic;zhttp;zws;zrest;zjrpc;zmcp;zfix
    /**
     * This file is part of the mingw-w64 runtime package.
     * No warranty is given; refer to the file DISCLAIMER within this pack
     */
    
    #ifndef _NETIOAPI_H_
    #define _NETIOAPI_H_
    
    #include <winapifamily.h>
    
    #if WINAPI_FAMILY_PARTITION (WINAPI_PARTITION_DESKTOP)
    
    #ifdef __cplusplus
    extern "C" {
    #endif
    
    #ifndef ANY_SIZE
    #define ANY_SIZE 1
    #endif
    
    #ifdef __IPHLPAPI_H__
    #define NETIO_STATUS DWORD
    #define NETIO_SUCCESS(x) ((x) == NO_ERROR)
    #define NETIOAPI_API_ WINAPI
    #else
    #include <ws2def.h>
    #ifndef __CYGWIN__
    #include <ws2ipdef.h>
    #endif
    #include <iprtrmib.h>
    #include <ifdef.h>
    #include <nldef.h>
    
    #define NETIO_STATUS NTSTATUS
    #define NETIO_SUCCESS(x) NT_SUCCESS (x)
    #define NETIOAPI_API_ NTAPI
    #endif
    
    #define _NETIOAPI_SUCCESS_
    #define NETIOAPI_API NETIO_STATUS NETIOAPI_API_
    
    #define IF_NAMESIZE NDIS_IF_MAX_STRING_SIZE
    
      typedef enum _MIB_NOTIFICATION_TYPE {
        MibParameterNotification,
    /tmp/z-raw-win-headers.nebMbG
    // Private frame layout and kernel-interface discovery.
    #ifndef ZpktNif_HH
    #define ZpktNif_HH
    #ifndef ZpktLib_HH
    #include <zof/ZpktLib.hh>
    #endif
    #include <linux/if_ether.h>
    #include <linux/rtnetlink.h>
    #include <netinet/in.h>
    #include <zof/ZtArray.hh>
    #include <zof/Zpkt.hh>
    #endif /* ZpktNif_HH */
    514:                         ZmqPGM_ERROR_XDEV,
    521:                    ZmqPGM_LOG_DEBUG ("parse_interface() failed: %s",
    531:                         ZmqPGM_ERROR_XDEV,
    538:                    ZmqPGM_LOG_DEBUG ("parse_interface() failed: %s",
    562:                ZmqPGM_LOG_DEBUG ("parse_interface() failed: %s",
    575:          ip.multicast() ? ZmqPGM_ERROR_XDEV : ZmqPGM_ERROR_NODEV,
    590:            ZmqPGM_LOG_DEBUG ("parse_interface() failed: %s",
    715:                        ZmqPGM_LOG_DEBUG ("parse_interface() failed: %s",
    775:                        ZmqPGM_LOG_DEBUG ("parse_interface() failed: %s",
    823:            ZmqPGM_LOG_DEBUG ("parse_interface() failed: %s",
    946:        if (!parse_interface(family, token, &ir, &parseError)) {
    1528:            if (!(sub_error && ZmqPGM_ERROR_XDEV == sub_error->code))
    ✓ • 0ms

## Activity

    $ ls /tmp/z-raw-win-headers.nebMbG | head; rg 'Zi|net/if' zpkt/itest/{zpktmlx_test,zpktdkfixture,zpktdkpackettest,zpktsf_test,zpktlooptest}.cc | grep '#include' | head -35; rg -n 'Zpkt|zpktdkfixture|zpktlooptest' zpkt/itest/CMakeLists.txt | head -30; head -25 zmq_pgm/src/ZmqPGMIndexToAddr.cc; rg -n 'iphlpapi|winsock2' zu/src/ZuLib.hh; ls /usr/bin/*mingw* | grep clang | head; cat build/mq-provider/CMakeCache.txt | grep -E 'Z_BUILD_(TEST|ROLE)|Z_ITEST|Z_ENABLE_TEST'
    hwloc
    hwloc.h
    iconv.h
    pcre.h
    zpkt/itest/zpktlooptest.cc:#include <net/if.h>
    zpkt/itest/zpktlooptest.cc:#include <zof/ZiPlatform.hh>
    zpkt/itest/zpktmlx_test.cc:#include <net/if.h>
    zpkt/itest/zpktmlx_test.cc:#include <zof/ZiLog.hh>
    zpkt/itest/zpktmlx_test.cc:#include <zof/ZiMultiplex.hh>
    zpkt/itest/zpktsf_test.cc:#include <net/if.h>
    zpkt/itest/zpktsf_test.cc:#include <zof/ZiLog.hh>
    zpkt/itest/zpktsf_test.cc:#include <zof/ZiMultiplex.hh>
    zpkt/itest/zpktdkpackettest.cc:#include <net/if.h>
    zpkt/itest/zpktdkfixture.cc:#include <net/if.h>
    zpkt/itest/zpktdkfixture.cc:#include <zof/ZiFile.hh>
    4:  target_link_libraries("${test}" PRIVATE Zpkt)
    7:if(TARGET Zpkt_afp)
    10:    Zpkt_AFP_MODULE="$<TARGET_FILE:Zpkt_afp>"
    11:    Zpkt_AFP_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/zpktafp_fixture.sh")
    12:  add_dependencies(zpktafp_test Zpkt_afp)
    13:  if(TARGET Zpkt_dpdk)
    15:      Zpkt_DPDK_MODULE="$<TARGET_FILE:Zpkt_dpdk>")
    16:    add_dependencies(zpktafp_test Zpkt_dpdk)
    20:if(TARGET Zpkt_xdp)
    23:  target_link_libraries(zpktpacket PRIVATE Zpkt)
    24:  target_compile_definitions(zpktpacket PRIVATE Zpkt_MODULE="$<TARGET_FILE:Zpkt_xdp>")
    25:  add_dependencies(zpktpacket Zpkt_xdp)
    27:  add_library(ZpktTestXdp MODULE EXCLUDE_FROM_ALL ../xdp/ZpktXdp.cc)
    28:  z_target_build_options(ZpktTestXdp)
    29:  target_compile_definitions(ZpktTestXdp PRIVATE Zpkt_XDP_TEST Zpkt_XDP_EXPORTS)
    30:  target_link_options(ZpktTestXdp PRIVATE LINKER:-Bsymbolic-functions)
    31:  target_link_libraries(ZpktTestXdp PRIVATE Zpkt "-Wl,--no-as-needed" Zpkt_xdp "-Wl,--as-needed")
    33:  foreach(test IN ITEMS zpktpackettest zpktfiltertest zpktwaketest zpktlooptest zpktniftest)
    35:    target_compile_definitions("${test}" PRIVATE Zpkt_XDP_MODULE="$<TARGET_FILE:Zpkt_xdp>")
    36:    add_dependencies("${test}" Zpkt_xdp)
    39:    target_link_libraries("${test}" PRIVATE Zpkt_xdp)
    41:  target_compile_definitions(zpktpackettest PRIVATE Zpkt_XDP_TEST_MODULE="$<TARGET_FILE:ZpktTestXdp>")
    42:  foreach(symbol IN ITEMS ZpktTestXdpDesc ZpktTestXdpPublish ZpktTestXdpCQ)
    45:  add_dependencies(zpktpackettest ZpktTestXdp)
    46:  target_compile_definitions(zpktlooptest PRIVATE
    47:    Zpkt_PACKET="$<TARGET_FILE:zpktpacket>"
    48:    Zpkt_FIXTURE="${PROJECT_SOURCE_DIR}/zpkt/util/zpktfixture.sh")
    49:  add_dependencies(zpktlooptest zpktpacket)
    52:if(TARGET Zpkt_dpdk)
    55:  add_library(ZpktTestDpdk MODULE EXCLUDE_FROM_ALL
    /* vim:ts=8:sts=8:sw=4:noai:noexpandtab
     *
     * Portable interface index to socket address function.  The underlying
     * socket implementation may manage separate numerical spaces for each
     * address family.
     *
     * DEPRECATED:  This API is invalid on modern Linux and AIX systems due to
     * implementation of IP aliasing which permits multiple addresses assigned
     * to a single interface index.
     *
     * Copyright (c) 2006-2011 Miru Limited.
     *
     * This library is free software; you can redistribute it and/or
     * modify it under the terms of the GNU Lesser General Public
     * License as published by the Free Software Foundation; either
     * version 2.1 of the License, or (at your option) any later version.
     *
     * This library is distributed in the hope that it will be useful,
     * but WITHOUT ANY WARRANTY; without even the implied warranty of
     * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
     * Lesser General Public License for more details.
     *
     * You should have received a copy of the GNU Lesser General Public
     * License along with this library; if not, write to the Free Software
     * Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
    Z_ITEST_MODULES:STRING=mq_pgm
    ✓ • 0ms

## Activity

    $ python3 - <<'PY'
        from pathlib import Path
        import re
        base=Path('zi/src')
        head=(base/'ZiIP.cc').read_text().split('// IP address')[0].replace('2024','2026')
        (base/'ZiIf.hh').write_text(head+'''// Network interface lookup
        
        #ifndef ZiIf_HH
        #define ZiIf_HH
        
        #ifndef ZiLib_HH
        #include <zof/ZiLib.hh>
        #endif
        
        namespace ZiIf {
          // Native interface name (the NetIO name on Windows). Zero means failure.
          ZiAPI unsigned nameToIndex(const char *name);
        }
        
        #endif /* ZiIf_HH */
        ''')
        (base/'ZiIf.cc').write_text(head+'''#include <zof/ZiIf.hh>
        
        #ifdef _WIN32
        #include <winsock2.h>
        #include <ws2tcpip.h>
        #include <iphlpapi.h>
        #else
        #include <net/if.h>
        #endif
        
        unsigned ZiIf::nameToIndex(const char *name)
        {
          return name && *name ? if_nametoindex(name) : 0;
        }
        ''')
        p=base/'CMakeLists.txt';s=p.read_text().replace('wsock32 dnsapi','wsock32 iphlpapi dnsapi')
        for ext in ('cc','hh'):s=s.replace('    ZiIP.'+ext,'    ZiIf.'+ext+'\n    ZiIP.'+ext)
        p.write_text(s)
        for d in ['zpkt/src','zpkt/itest','zmq_pgm/src']:
         for p in Path(d).glob('*.cc'):
          s=p.read_text()
          if 'if_nametoindex' not in s: continue
          s=s.replace('if_nametoindex','ZiIf::nameToIndex')
          s=re.sub(r'(?m)^(#include <zof/(?:Zi|Zpkt)|#include "ZmqPGMI18n_)',r'#include <zof/ZiIf.hh>\n\1',s,count=1)
          assert 'ZiIf.hh' in s,p
          s=s.replace('ip.resolve(ifname)','ip.resolve(ZuCSpan{ifname, strlen(ifname)})').replace('ip.resolve(group)','ip.resolve(text)')
          p.write_text(s)
        PY
        rg 'ZiIf.hh|if_nametoindex' zpkt/{src,itest} zmq_pgm/src; git diff --check
    Traceback (most recent call last):
      File "<stdin>", line 45, in <module>
    AssertionError: zpkt/itest/zpktdkpackettest.cc
    zpkt/itest/zpktmlx_test.cc:    m_address.sll_ifindex = int(if_nametoindex(interface));
    zpkt/itest/zpktdkfixture.cc:    if (entry.mac && !if_nametoindex(entry.name)) {
    zpkt/src/ZpktNif.cc:#include <zof/ZiIf.hh>
    zpkt/itest/zpktdkpackettest.cc:  flowIndex = if_nametoindex("net_ring_packet");
    zpkt/src/ZpktIngress.cc:#include <zof/ZiIf.hh>
    zpkt/itest/zpktlooptest.cc:#include <zof/ZiIf.hh>
    zpkt/itest/zpktsf_test.cc:#include <zof/ZiIf.hh>
    zmq_pgm/src/ZmqPGMIndexToAddr.cc:        const unsigned i = if_nametoindex(ifa->ifa_name);
    zmq_pgm/src/ZmqPGMIF.cc:          if_nametoindex(ifa->ifa_name);
    zmq_pgm/src/ZmqPGMIF.cc: * We could use if_nametoindex() but we might as well check that the interface is
    zmq_pgm/src/ZmqPGMIF.cc:    check_ifname = if_nametoindex(ifname) != 0;
    zmq_pgm/src/ZmqPGMIF.cc:        const unsigned ifindex = if_nametoindex(ifa->ifa_name);
    ✓ • 0ms

## Activity

    $ head -16 /tmp/pgm-memory-build.log; rg 'ZiIf.hh|if_nametoindex' zpkt/{src,itest} zmq_pgm/src; head -35 zpkt/itest/zpktdkpackettest.cc; ls -ld build/mq/include/zof/ZiIf.hh; x86_64-w64-mingw32-g++ -std=gnu++23 -D_WIN32_WINNT=0x0A00 -DUNICODE -D_UNICODE -DZi_EXPORTS -Ibuild/mq/include -c zi/src/ZiIf.cc -o /tmp/ZiIf-win.o 2>&1 | head -30; rg -n 'ZiIf|ZiIP' zi/src/CMakeLists.txt; cat build/mq-provider/CMakeCache.txt | grep -i 'TEST_MODULES'
    ninja: warning: premature end of file; recovering
    [0/1] Re-running CMake...
    -- Z components: mq_pgm -> u;m;t;e;f;i;mq;mq_pgm
    -- Z unit modules: mq;mq_pgm;i
    -- Z itest modules: mq_pgm;i
    -- Z examples modules: i
    -- Configuring done (0.2s)
    -- Generating done (0.1s)
    -- Build files have been written to: /home/ubuntu/src/z/build/mq
    ninja: warning: premature end of file; recovering
    [1/44] Building CXX object zi/src/CMakeFiles/Zi.dir/ZiIf.cc.o
    [2/44] Linking CXX shared library zi/src/libZi-0.1.0.so
    [3/44] Linking CXX shared library zmq/src/libZmq-0.1.0.so
    [4/44] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMError.cc.o
    [5/44] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMGSI.cc.o
    [6/44] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMCPU.cc.o
    zpkt/src/ZpktIngress.cc:#include <zof/ZiIf.hh>
    zpkt/src/ZpktNif.cc:#include <zof/ZiIf.hh>
    zpkt/itest/zpktmlx_test.cc:#include <zof/ZiIf.hh>
    zpkt/itest/zpktdkfixture.cc:#include <zof/ZiIf.hh>
    zpkt/itest/zpktsf_test.cc:#include <zof/ZiIf.hh>
    zmq_pgm/src/ZmqPGMIndexToAddr.cc:#include <zof/ZiIf.hh>
    zpkt/itest/zpktdkpackettest.cc:#include <zof/ZiIf.hh>
    zpkt/itest/zpktlooptest.cc:#include <zof/ZiIf.hh>
    zmq_pgm/src/ZmqPGMIF.cc:#include <zof/ZiIf.hh>
    //  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
    //  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2
    
    // (c) Copyright 2026 Huw Rogers
    // This code is licensed by the MIT license (see LICENSE for details)
    
    #include <dlfcn.h>
    #include <net/if.h>
    #include <string.h>
    #include <unistd.h>
    #include <iostream>
    
    #include <rte_bus.h>
    #include <rte_dev.h>
    #include <rte_ethdev.h>
    #include <rte_flow.h>
    #include <rte_mbuf.h>
    
    #include <zof/ZuTestUtil.hh>
    
    #include <zof/ZiIf.hh>
    #include "../dpdk/ZpktDpdkPool.hh"
    #include "zpktdkfixture.hh"
    
    using namespace ZuTestUtil;
    using namespace ZpktDpdkTest;
    using namespace Zpkt::Dpdk::ReturnPoint;
    
    struct ReturnGate {
      ZmAtomic<unsigned> point{0};
      ZmSemaphore reached, proceed;
    
      void arm(unsigned p) { point = p; }
      void observe(unsigned p) {
        if (point == p && point.xch(0)) {
    lrwxrwxrwx 1 ubuntu ubuntu 33 Dec 22 12:38 build/mq/include/zof/ZiIf.hh -> /home/ubuntu/src/z/zi/src/ZiIf.hh
    In file included from build/mq/include/zof/ZuIOResult.hh:16,
                     from build/mq/include/zof/ZiLib.hh:33,
                     from build/mq/include/zof/ZiIf.hh:13,
                     from zi/src/ZiIf.cc:7:
    build/mq/include/zof/ZuPrint.hh:79:44: warning: friend declaration ‘ZuPrintFn ZuPrintType(ZuPrintPtr<T>*)’ declares a non-template function [-Wnon-template-friend]
       79 |   friend ZuPrintFn ZuPrintType(ZuPrintPtr *);
          |                                            ^
    build/mq/include/zof/ZuPrint.hh:79:44: note: (if this is not what you intended, make sure the function template has already been declared and add ‘<>’ after the function name here)
    19:    ZiIf.cc
    20:    ZiIP.cc
    43:    ZiIf.hh
    44:    ZiIP.hh
    Z_ITEST_MODULES:STRING=mq_pgm
    Z_TEST_MODULES:STRING=
    ✓ • 1.86s

## Activity

    $ x86_64-w64-mingw32-g++ -shared /tmp/ZiIf-win.o -liphlpapi -o /tmp/ZiIf-win.dll && x86_64-w64-mingw32-objdump -p /tmp/ZiIf-win.dll | grep -Ei 'if_nametoindex|iphlpapi|nameToIndex'; rg -n 'error:|warning:' /tmp/pgm-memory-build.log | head; head -16 /tmp/pkt-ziif-build.log; cat zmq_pgm/src/ZmqPGMGetNodeAddr.cc | head -34; rg -n 'network|host' zmq_pgm/src/ZmqPGMIF.cc | head -18; git diff --stat | head -33; ls /usr/bin/wine*
        DLL Name: IPHLPAPI.DLL
        00009150  <none>  015a  if_nametoindex
        [   0] +base[   1]  0000 _ZN4ZiIf11nameToIndexEPKc
    1:ninja: warning: premature end of file; recovering
    10:ninja: warning: premature end of file; recovering
    [0/1] Re-running CMake...
    -- Z components: mq_pgm;utcp;pkt_afp -> u;m;t;e;f;i;mq;mq_pgm;pkt;utcp;pkt_afp
    -- Z itest modules: mq_pgm
    -- Z examples modules: i
    -- Configuring done (0.2s)
    -- Generating done (0.1s)
    -- Build files have been written to: /home/ubuntu/src/z/build/mq-provider
    /* vim:ts=8:sts=8:sw=4:noai:noexpandtab
     *
     * Portable function to return the nodes IP address.  IPv6 addressing
     * is often complicated on dual-stack machines that are configured to
     * only resolve an IPv4 address against the node name.  In such
     * circumstances the primary IPv6 for the interface with that IPv4
     * address is taken as the node address.
     *
     * Copyright (c) 2006-2011 Miru Limited.
     *
     * This library is free software; you can redistribute it and/or
     * modify it under the terms of the GNU Lesser General Public
     * License as published by the Free Software Foundation; either
     * version 2.1 of the License, or (at your option) any later version.
     *
     * This library is distributed in the hope that it will be useful,
     * but WITHOUT ANY WARRANTY; without even the implied warranty of
     * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
     * Lesser General Public License for more details.
     *
     * You should have received a copy of the GNU Lesser General Public
     * License along with this library; if not, write to the Free Software
     * Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
     */
    
    #include "ZmqPGMI18n_.hh"
    #include "ZmqPGMFramework_.hh"
    
    namespace Zmq::PGMImpl {
    
    bool getMulticastEnabledNodeAddr(
      sa_family_t family, sockaddr *addr, socklen_t size, Error **error)
    {
      ifaddrs *list;
    3: * network interface handling.
    93:static inline bool is_network_char (const int, const char) ;
    275:/* discover default network parameter */
    278:        char network[INET6_ADDRSTRLEN], group[INET6_ADDRSTRLEN];
    283:        sockaddrNtop ((struct sockaddr*)&ifaddr, network, sizeof (network));
    300:        ZmqPGM_INFO (ZmqPGM_TR("Default network: \"%s;%s\""), network, group);
    305:          "Failed to discover default network parameters, verify hostname "
    312:    const struct in_addr* __restrict__    addr,        /* host byte order */
    371: *       <hostname>
    372: *       <nss network name>
    397:    bool check_inet_network = false, check_inet6_network = false;
    431:            check_inet6_network = true;    /* may be a network IP or CIDR block */
    438: * For IPv4 use compatibiltiy API with in_addr in host byte order.
    444:        ZmqPGM_LOG_DEBUG ("IPv4 network address: %s", inet_ntoa (t));
    450:                     ZmqPGM_TR("Expecting network interface address, found IPv4 "
    451:                       "multicast network %s%s%s"),
    466:        check_inet_network = true;
    469:/* For IPv6 use an internal API that mimicks inet_network but works with sockaddr
     arc/zmq/index.md                   |    1 +
     zi/src/CMakeLists.txt              |    4 +-
     zmq_pgm/PROVENANCE.md              |    4 +-
     zmq_pgm/src/CMakeLists.txt         |   19 +-
     zmq_pgm/src/ZmqPGMCPU.cc           |    4 -
     zmq_pgm/src/ZmqPGMChecksum.cc      |    3 -
     zmq_pgm/src/ZmqPGMConfig.hh.in     |   16 -
     zmq_pgm/src/ZmqPGMEngine.cc        |   11 -
     zmq_pgm/src/ZmqPGMError.cc         |    3 -
     zmq_pgm/src/ZmqPGMFramework_.hh    |    3 -
     zmq_pgm/src/ZmqPGMGSI.cc           |    3 -
     zmq_pgm/src/ZmqPGMGaloisTables.cc  |    3 -
     zmq_pgm/src/ZmqPGMGetIfAddrs.cc    | 1126 +-----------------------------------
     zmq_pgm/src/ZmqPGMGetIfAddrs_.hh   |   43 +-
     zmq_pgm/src/ZmqPGMGetNetByName.cc  |  301 ----------
     zmq_pgm/src/ZmqPGMGetNetByName_.hh |   47 --
     zmq_pgm/src/ZmqPGMGetNodeAddr.cc   |  333 +----------
     zmq_pgm/src/ZmqPGMGetNodeAddr_.hh  |    2 -
     zmq_pgm/src/ZmqPGMHistogram.cc     |    3 -
     zmq_pgm/src/ZmqPGMIF.cc            |  594 ++-----------------
     zmq_pgm/src/ZmqPGMIndexToAddr.cc   |    8 +-
     zmq_pgm/src/ZmqPGMIndexToName.cc   |    3 -
     zmq_pgm/src/ZmqPGMInetLnaOf.cc     |    4 -
     zmq_pgm/src/ZmqPGMInetNetwork.cc   |    3 -
     zmq_pgm/src/ZmqPGMMD5.cc           |    3 -
     zmq_pgm/src/ZmqPGMMem.cc           |  289 ---------
     zmq_pgm/src/ZmqPGMMem.hh           |   67 ---
     zmq_pgm/src/ZmqPGMMem_.hh          |   34 --
     zmq_pgm/src/ZmqPGMNameToIndex.cc   |  263 ---------
     zmq_pgm/src/ZmqPGMNameToIndex_.hh  |   41 --
     zmq_pgm/src/ZmqPGMNet.cc           |    3 -
     zmq_pgm/src/ZmqPGMPacketBuf.cc     |    3 -
     zmq_pgm/src/ZmqPGMPacketBuf.hh     |    5 -
    ls: cannot access '/usr/bin/wine*': No such file or directory
    ✗ (2) • 102ms

## Activity

    $ export ZPROVE_JS="$PWD/deps/pnpm/zverify/pnpm-274853ba902d433fd557/node_modules/zprove/bin/zprove.js"; cmake --build build/mq-provider --target Zpkt -j3 > /tmp/pkt-ziif-build.log 2>&1; status=$?; tail -18 /tmp/pkt-ziif-build.log; exit $status
    [0/1] Re-running CMake...
    -- Z components: mq_pgm;utcp;pkt_afp -> u;m;t;e;f;i;mq;mq_pgm;pkt;utcp;pkt_afp
    -- Z itest modules: mq_pgm
    -- Z examples modules: i
    -- Configuring done (0.2s)
    -- Generating done (0.1s)
    -- Build files have been written to: /home/ubuntu/src/z/build/mq-provider
    [1/6] Building CXX object zi/src/CMakeFiles/Zi.dir/ZiIf.cc.o
    [2/6] Linking CXX shared library zi/src/libZi-0.1.0.so
    [3/6] Building CXX object zpkt/src/CMakeFiles/Zpkt.dir/ZpktIngress.cc.o
    [4/6] Building CXX object zpkt/src/CMakeFiles/Zpkt.dir/ZpktNif.cc.o
    [5/6] Linking CXX shared library zpkt/src/libZpkt-0.1.0.so
    ✓ • 5.72s

## Activity

    $ tail -7 /tmp/{pgm-memory,pkt-ziif}-build.log 2>/dev/null || true; sed -n '362,386p;564,588p;620,664p;842,905p' zmq_pgm/src/ZmqPGMIF.cc; rg -n 'getaddrinfo|nss network|NSS|PGM_NETDB|network name' zmq_pgm/src; rg -n 'if_name|if_index|IF_NAMESIZE|IFNAMSIZ|IFF_' zpkt/itest/{zpktdkfixture,zpktdkpackettest,zpktlooptest,zpktmlx_test,zpktsf_test}.cc; cat /tmp/pkt-ziif-build.log | tail -7; tail -6 /tmp/pgm-memory-build.log; cat zi/test/README | head -10; rg -n 'host|resolve' zi/src/ZiResolver.cc | head -24
    }
    
    /* parse interface entity into an interface-request structure.
     *
     * e.g.  eth0
     *       1.2.3.4
     *       1.2
     *       abcd::
     *       [abcd::]
     *       <hostname>
     *       <nss network name>
     *
     * special addresses should be ignored:
     *
     * local physical link: 169.254.0.0/16, fe80::/64
     * broadcast: 255.255.255.255
     * multicast: 224.0.0.0/4 (224.0.0.0 to 239.255.255.255), ff00::/8
     *
     * We could use ZiIf::nameToIndex() but we might as well check that the interface is
     * actually UP and capable of multicast traffic.
     *
     * returns TRUE on success, FALSE on error and sets error appropriately.
     */
    
    static
                      (*error)->message.ndata());
                return false;
            }
        }
    
      if (!check_addr) {
        check_ifname = ZiIf::nameToIndex(ifname) != 0;
        if (!check_ifname) {
          ZiIP ip;
          if (ip.resolve(ZuCSpan{ifname, strlen(ifname)}) != Zi::OK || ip.multicast() ||
              (family == AF_INET && !ip.v4()) || (family == AF_INET6 && !ip.v6())) {
            setError(error, ZmqPGM_ERROR_DOMAIN_IF,
              ip.multicast() ? ZmqPGM_ERROR_XDEV : ZmqPGM_ERROR_NODEV,
              ZmqPGM_TR("Invalid interface or host %s"), ifname);
            return false;
          }
          ZiSockAddr host{ip, 0};
          memcpy(addr, host.sa(), host.len());
          check_addr = true;
        }
      }
    
    /* iterate through interface list and match device name, ip or net address */
        if (!getIfAddrs (&ifap, error)) {
            prefixError (error,
    /* Some faulty systems may fail, handle this situation without raising an assertion. */
            const bool has_valid_if_name = (ifindex > 0);
    
    /* check numeric host */
            if (check_addr)
            {
                {
                    if (0 == sockaddrCmp (ifa->ifa_addr,
                      (const struct sockaddr*)addr))
                    {
                        if (!has_valid_if_name)
                            ZmqPGM_WARN (ZmqPGM_TR(
                              "Interface %s does not resolve to an interface "
                              "index, multicast traffic will follow the "
                              "systems routing table and may appear on a "
                              "different network than specified."),
                              ir->ir_name);
                        strncpyS (ir->ir_name, IF_NAMESIZE, ifa->ifa_name,
                          _TRUNCATE);
                        ir->ir_flags = ifa->ifa_flags;
                        if (ir->ir_flags & IFF_LOOPBACK)
                            ZmqPGM_WARN (ZmqPGM_TR(
                              "Interface %s reports as a loopback device."),
                              ir->ir_name);
                        if (!(ir->ir_flags & IFF_MULTICAST))
                            ZmqPGM_WARN (ZmqPGM_TR(
                              "Interface %s reports as a non-multicast "
                              "capable device."), ir->ir_name);
                        ir->ir_interface = ifindex;
                        memcpy (&ir->ir_addr, ifa->ifa_addr,
                          sockaddrLen (ifa->ifa_addr));
                        freeifaddrs (ifap);
    #ifdef IF_DEBUG
                        {
                            [[maybe_unused]] char s[InterfaceTextSize];
                            ZmqPGM_LOG_DEBUG
                              ("parse_interface (\"%s\") evaluated as { %s "
                              "}.",
                                ifname, interface_req_to_string (ir, s,
                                  sizeof (s)));
                        }
    #endif
                        return true;
                    }
                }
     * deferred to libc.
     *
     * Zone indices are ignored as interface specification is already available.
     *
     * reserved addresses may flag warnings:
     *
     * 224.0.0.0/24 for local network control
     * 224.0.1/24 for internetwork control
     * 169.254.255.255, ff02::1 all local nodes on segment
     * ff02::2 all routers
     * ff05::1 all nodes
     * ff0x::fb multicast DNS
     * ff0x::108 NIS
     * ff05::1:3 DHCP
     *
     * returns TRUE on success, FALSE on error and sets error appropriately.
     */
    
    static
    bool
    parse_group (
        const int          family,    /* AF_UNSPEC | AF_INET | AF_INET6 */
        const char*     __restrict__ group,    /* NULL terminated */
        struct sockaddr* __restrict__ addr,
          /* pointer to sockaddr_storage for writing */
        Error**     __restrict__ error
        )
    {
    /* pre-conditions */
        ZmAssert(AF_INET == family || AF_INET6 == family || AF_UNSPEC == family);
        ZmAssert(NULL != group);
        ZmAssert(NULL != addr);
    
        ZmqPGM_LOG_DEBUG ("parse_group (family:%s group:%s%s%s addr:%p error:%p)",
            familyString (family),
            group ? "\"" : "", group ? group : "(null)", group ? "\"" : "",
            (const void*)addr,
            (const void*)error);
    
      ZuCSpan text{group, strlen(group)};
      ZiIP ip;
      if (text.length() > 2 && text[0] == '[' && text[text.length() - 1] == ']') {
        ZiIP::parse(ip, ZuCSpan{text.data() + 1, text.length() - 2});
      } else {
        ip.resolve(text);
      }
      if (!ip.multicast() || (family == AF_INET && !ip.v4()) ||
          (family == AF_INET6 && !ip.v6())) {
        setError(error, ZmqPGM_ERROR_DOMAIN_IF, ZmqPGM_ERROR_INVAL,
          ZmqPGM_TR("Invalid multicast group %s"), group);
        return false;
      }
      ZiSockAddr endpoint{ip, 0};
      memcpy(addr, endpoint.sa(), endpoint.len());
      return true;
    }
    
    /* parse an interface entity from a network parameter.
     *
     * family can be unspecified - AF_UNSPEC, can return interfaces with the unspecified
     * address family
     *
     * examples:  "eth0"
     *           "hme0,hme1"
    zmq_pgm/src/ZmqPGMIF.cc:372: *       <nss network name>
    zmq_pgm/src/ZmqPGMIF.cc:506:        const int eai = getaddrinfo (ifname, NULL, &hints, &res);
    zmq_pgm/src/ZmqPGMIF.cc:1645:          ("pgm_getaddrinfo (network:%s%s%s hints: {family:%s} res:%p error:%p)",
    zmq_pgm/src/ZmqPGMIF.cc:1651:        ZmqPGM_LOG_DEBUG ("pgm_getaddrinfo (network:%s%s%s hints:%p res:%p error:%p)",
    zmq_pgm/src/ZmqPGMSockaddr.cc:252:    const int status = getaddrinfo (src, NULL, &hints, &result);
    zmq_pgm/src/ZmqPGMSockaddr.cc:437:    const int e = getaddrinfo (src, NULL, &hints, &result);
    zmq_pgm/src/ZmqPGMInetNetwork.cc:261:/* getaddrinfo cannot parse IPv6 addresses with subnet declarations, so
    zmq_pgm/src/ZmqPGMInetNetwork.cc:270:        if (0 == getaddrinfo (s, NULL, &hints, &result)) {
    zmq_pgm/src/ZmqPGMInetNetwork.cc:275:        ZmqPGM_LOG_DEBUG ("getaddrinfo(AF_INET6, \"%s\") failed.", s);
    zmq_pgm/src/ZmqPGMInetNetwork.cc:281:    if (0 != getaddrinfo (s2, NULL, &hints, &result)) {
    zmq_pgm/src/ZmqPGMInetNetwork.cc:282:        ZmqPGM_LOG_DEBUG ("getaddrinfo(AF_INET) failed parsing network part '%s'", s2);
    zmq_pgm/src/ZmqPGMGSI.cc:146:    retval = getaddrinfo (hostname, NULL, &hints, &res);
    zmq_pgm/src/ZmqPGMGSI.cc:156:/* NB: getaddrinfo may return multiple addresses, one per interface & family, only the first
    zpkt/itest/zpktdkpackettest.cc:90:    info->if_index = flowIndex;
    -- Generating done (0.1s)
    -- Build files have been written to: /home/ubuntu/src/z/build/mq-provider
    [1/6] Building CXX object zi/src/CMakeFiles/Zi.dir/ZiIf.cc.o
    [2/6] Linking CXX shared library zi/src/libZi-0.1.0.so
    [3/6] Building CXX object zpkt/src/CMakeFiles/Zpkt.dir/ZpktIngress.cc.o
    [4/6] Building CXX object zpkt/src/CMakeFiles/Zpkt.dir/ZpktNif.cc.o
    [5/6] Linking CXX shared library zpkt/src/libZpkt-0.1.0.so
    [20/44] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMMessages.cc.o
    [21/44] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMPacketBuf.cc.o
    [22/44] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMNet.cc.o
    [23/44] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMPacketParse.cc.o
    [24/44] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMRateControl.cc.o
    [25/44] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMPacketTest.cc.o
    For multicast loopback testing:
    
    # set up loopback interface for multicast
    sudo ip link set dev lo multicast on
    sudo ip route add 224.0.0.0/28 dev lo
    
    # -b bind to INADDR_ANY:27413
    # -M/-G subscribe to multicast group 239.255.90.105 (aka 239.255.Z.i)
    # -d/-D/-T send to multicast group 239.255.90.105 port 27412 with TTL 0
    ./ZiMxUDPServer -b :27413 -M -G 239.255.90.105/127.0.0.1 -d 239.255.90.105:27412 -D 127.0.0.1 -T 0
    7:// asynchronous DNS and host resolver
    25:    void *, int, int, struct hostent *);
    27:    void *, int, int, struct hostent *);
    41:static Zi::Name hostName(const Host &host)
    43:  return Zi::Name{host};
    46:static void setHost(Host &host, ZuCSpan s)
    48:  host = s;
    139:  void *arg, int status, int, struct hostent *host)
    142:  auto resolver = Main::instance();
    143:  if (status == ARES_SUCCESS && host && host->h_addr_list) {
    144:    for (char **addr = host->h_addr_list;
    147:      if (!query->resolveFn(ResolveResult{
    157:  bool cancelled = resolver->queryCancelled_(query);
    158:  auto fn = ZuMv(query->resolveFn);
    159:  resolver->delQuery_(query);
    169:  void *arg, int status, int, struct hostent *host)
    172:  auto resolver = Main::instance();
    173:  if (status == ARES_SUCCESS && host && host->h_addr_list) {
    174:    for (char **addr = host->h_addr_list;
    177:      if (!query->resolveFn(ResolveResult{
    187:  bool cancelled = resolver->queryCancelled_(query);
    188:  auto fn = ZuMv(query->resolveFn);
    189:  resolver->delQuery_(query);
    202:  auto resolver = Main::instance();
    ✓ • 0ms

## Activity

    $ sed -n '830,847p' zmq_pgm/src/ZmqPGMIF.cc; head -40 zmq_pgm/src/ZmqPGMGetNodeAddr_.hh; cat /tmp/pgm-memory-build.log | tail -7; sed -n '125,170p;298,334p' zi/src/ZiResolver.cc; rg -n 'if_indextoname|IF_MAX_STRING_SIZE' /usr/x86_64-w64-mingw32/include/netioapi.h; rg -n 'nameToIndex' zpkt/itest; rg -n 'getIfAddrs|ifaddrs|ZiIf' zmq_pgm/src/ZmqPGMIndexToAddr.cc; rg -n 'ZiIf' zi/src/ZiIf.*; git status --short | tail -11
        {
            [[maybe_unused]] char s[InterfaceTextSize];
            ZmqPGM_LOG_DEBUG ("parse_interface (\"%s\") evaluted as { %s }.",
                ifname, interface_req_to_string (ir, s, sizeof (s)));
        }
    #endif
        freeifaddrs (ifap);
        return true;
    }
    
    /* parse one multicast address, conflict resolution of multiple address families of DNS multicast
     * names is
     * deferred to libc.
     *
     * Zone indices are ignored as interface specification is already available.
     *
     * reserved addresses may flag warnings:
     *
    /* vim:ts=8:sts=8:sw=4:noai:noexpandtab
     *
     * portable function to return node IP address.
     *
     * Copyright (c) 2006-2010 Miru Limited.
     *
     * This library is free software; you can redistribute it and/or
     * modify it under the terms of the GNU Lesser General Public
     * License as published by the Free Software Foundation; either
     * version 2.1 of the License, or (at your option) any later version.
     *
     * This library is distributed in the hope that it will be useful,
     * but WITHOUT ANY WARRANTY; without even the implied warranty of
     * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
     * Lesser General Public License for more details.
     *
     * You should have received a copy of the GNU Lesser General Public
     * License along with this library; if not, write to the Free Software
     * Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
     */
    
    #ifndef ZmqPGMGetNodeAddr__HH
    #define ZmqPGMGetNodeAddr__HH
    
    #if !defined (ZmqPGMFramework_Inside) && !defined (ZmqPGM_COMPILATION)
    #    error "Only <ZmqPGMFramework_.hh> can be included directly."
    #endif
    
    
    #ifndef _WIN32
    #    include <sys/types.h>
    #    include <sys/socket.h>
    #    include <netdb.h>
    #endif
    #include "ZmqPGMTypes.hh"
    #include "ZmqPGMError.hh"
    
    namespace Zmq::PGMImpl {
    
     bool getMulticastEnabledNodeAddr (const sa_family_t, struct sockaddr*__restrict__,
    [24/44] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMRateControl.cc.o
    [25/44] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMPacketTest.cc.o
    [26/44] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMRecv.cc.o
    [27/44] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMReedSolomon.cc.o
    [28/44] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMReceiver.cc.o
    [29/44] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMSockaddr.cc.o
    [30/44] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMRx.cc.o
    {
      return [](ZeException e) {
        ZiLOG(Fatal, "ZiResolver", ZuMv(e));
      };
    }
    
    static void schedParams(Params &params)
    {
      params.scheduler()
        .id("ZiResolver")
        .nThreads(1);
    }
    
    void ZiResolver_AQueryCB(
      void *arg, int status, int, struct hostent *host)
    {
      ZmRef<Query> query{static_cast<Query *>(arg)};
      auto resolver = Main::instance();
      if (status == ARES_SUCCESS && host && host->h_addr_list) {
        for (char **addr = host->h_addr_list;
        *addr && !query->stopped && !query->cancelled(); ++addr) {
          ++query->emitted;
          if (!query->resolveFn(ResolveResult{
            ZiIP{*reinterpret_cast<const in_addr *>(*addr)}})) {
        query->stopped = true;
        break;
          }
        }
      }
      if (status == ARES_SUCCESS) query->status = ARES_SUCCESS;
      else if (query->status == ARES_ENOTFOUND) query->status = status;
      if (--query->pending) return;
      bool cancelled = resolver->queryCancelled_(query);
      auto fn = ZuMv(query->resolveFn);
      resolver->delQuery_(query);
      if (!cancelled) {
        if (!query->emitted)
          fn(ResolveResult{aresError(query->status)});
        else if (!query->stopped)
          fn(ResolveResult{});
      }
    }
    
    void ZiResolver_AAAAQueryCB(
      void *arg, int status, int, struct hostent *host)
    {
    ZmRef<Query> Main::resolve(Host host, ResolveFn fn)
    {
      return instance()->resolve_(ZuMv(host), ZuMv(fn));
    }
    
    ZmRef<Query> Main::name(ZiIP ip, NameFn fn)
    {
      return instance()->name_(ip, ZuMv(fn));
    }
    
    ZmRef<Query> Main::query(
      Host host, uint16_t type, uint16_t class_, QueryFn fn)
    {
      return instance()->query_(ZuMv(host), type, class_, ZuMv(fn));
    }
    
    void Main::txt(const DNSMsg &dns, TxtFn fn)
    {
      instance()->txt_(dns, ZuMv(fn));
    }
    
    void Main::cancel(ZmRef<Query> handle)
    {
      instance()->cancel_(ZuMv(handle));
    }
    
    bool Main::initialized() const
    {
      Guard guard(m_lock);
      return m_params.is<Params>();
    }
    
    void Main::addQuery_(ZmRef<Query> query)
    {
      m_queries.addNode(ZuMv(query));
    }
    
    42:#define IF_NAMESIZE NDIS_IF_MAX_STRING_SIZE
    65:    WCHAR Alias[IF_MAX_STRING_SIZE + 1];
    66:    WCHAR Description[IF_MAX_STRING_SIZE + 1];
    375:  PCHAR NETIOAPI_API_ if_indextoname (NET_IFINDEX InterfaceIndex, PCHAR InterfaceName);
    zpkt/itest/zpktlooptest.cc:62:  auto beforeA = ZiIf::nameToIndex("zpktp0"), beforeB = ZiIf::nameToIndex("zpktp1");
    zpkt/itest/zpktlooptest.cc:78:    ZuCheckRT(ZiIf::nameToIndex("zpktp0") == beforeA && ZiIf::nameToIndex("zpktp1") == beforeB,
    zpkt/itest/zpktsf_test.cc:139:    m_address.sll_ifindex = int(ZiIf::nameToIndex(interface));
    zpkt/itest/zpktmlx_test.cc:126:    m_address.sll_ifindex = int(ZiIf::nameToIndex(interface));
    zpkt/itest/zpktdkfixture.cc:126:    if (entry.mac && !ZiIf::nameToIndex(entry.name)) {
    zpkt/itest/zpktdkpackettest.cc:172:  flowIndex = ZiIf::nameToIndex("net_ring_packet");
    28:#include <zof/ZiIf.hh>
    72:    struct ifaddrs *ifap, *ifa;
    73:    if (!getIfAddrs (&ifap, error)) {
    85:        const unsigned i = ZiIf::nameToIndex(ifa->ifa_name);
    92:            freeifaddrs (ifap);
    102:    freeifaddrs (ifap);
    zi/src/ZiIf.hh:9:#ifndef ZiIf_HH
    zi/src/ZiIf.hh:10:#define ZiIf_HH
    zi/src/ZiIf.hh:16:namespace ZiIf {
    zi/src/ZiIf.hh:21:#endif /* ZiIf_HH */
    zi/src/ZiIf.cc:7:#include <zof/ZiIf.hh>
    zi/src/ZiIf.cc:17:unsigned ZiIf::nameToIndex(const char *name)
     M zmq_pgm/src/ZmqPGMWsaError.cc
     M zpkt/itest/zpktdkfixture.cc
     M zpkt/itest/zpktdkpackettest.cc
     M zpkt/itest/zpktlooptest.cc
     M zpkt/itest/zpktmlx_test.cc
     M zpkt/itest/zpktsf_test.cc
     M zpkt/src/ZpktIngress.cc
     M zpkt/src/ZpktNif.cc
    ?? arc/zmq/009_pgm_build_config/
    ?? zi/src/ZiIf.cc
    ?? zi/src/ZiIf.hh
    ✓ • 59ms

## Activity

    $ rg 'using (Host|Resolve|ZiResolver)|class .*Main' zi/src/ZiResolver.hh; rg -n 'ZmBlock<|ZiResolver::resolve' zi/test/ZiResolverTest.cc | head -16; rg 'ZmqPGM_ERROR_NODEV|freeifaddrs|return false' zmq_pgm/src/ZmqPGMIF.cc | grep -n 'freeifaddrs'; tail -8 /tmp/pgm-memory-build.log; rg 'ZiIf|ZiIP' zi/test/ZiPlatformTest.cc; rg 'ZmqPGMGetIfAddrs|ZmqPGMGetNodeAddr' zmq_pgm/src/ZmqPGMFramework_.hh; sed -n '798,837p' zmq_pgm/src/ZmqPGMIF.cc; rg 'IF_NAMESIZE|net/if' zpkt/itest/zpktlooptest.cc
    using Host = Zi::Hostname;
    using ResolveResult = ZuUnion<void, ZiIP, Event>;
    using ResolveFn = ZmFn<bool(ResolveResult),
    class Main;
    class ZiAPI Main : private ZmEngine<Main> {
    using ZiResolver = ZiResolver_::Main;
    using ZiResolverParams = ZiResolver_::Params;
    using ZiResolverHost = ZiResolver_::Host;
    using ZiResolverEvent = ZiResolver_::Event;
    using ZiResolverResolveResult = ZiResolver_::ResolveResult;
    using ZiResolverNameResult = ZiResolver_::NameResult;
    using ZiResolverQueryResult = ZiResolver_::QueryResult;
    using ZiResolverTXTResult = ZiResolver_::TXTResult;
    using ZiResolverResolveFn = ZiResolver_::ResolveFn;
    using ZiResolverNameFn = ZiResolver_::NameFn;
    using ZiResolverQueryFn = ZiResolver_::QueryFn;
    using ZiResolverTxtFn = ZiResolver_::TxtFn;
    using ZiResolverQuery = ZiResolver_::Query;
    277:    ZiResolver::resolve("resolver.test", ZiResolver_::ResolveFn{
    306:  ZiResolver::resolve("127.0.0.1",
    340:  ZiResolver::resolve("::1",
    371:  ZiResolver::resolve("resolver.test",
    412:  ZiResolver::resolve("resolver.test",
    658:  ZiResolver::resolve("resolver.test", ZiResolver_::ResolveFn{
    1:    freeifaddrs (ifap);
    12:                    freeifaddrs (ifap);
    13:                    freeifaddrs (ifap);
    15:                    freeifaddrs (ifap);
    18:        freeifaddrs (ifap);
    20:    freeifaddrs (ifap);
    [28/44] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMReceiver.cc.o
    [29/44] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMSockaddr.cc.o
    [30/44] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMRx.cc.o
    [31/44] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMRxWindow.cc.o
    [32/44] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMSocket.cc.o
    [33/44] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMTSI.cc.o
    [34/44] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMTimer.cc.o
    [35/44] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMSource.cc.o
    #include "ZmqPGMGetIfAddrs_.hh"
    #include "ZmqPGMGetNodeAddr_.hh"
    /* skip loopback and non-multicast capable devices */
                if ((ir->ir_flags & IFF_LOOPBACK) || !(ir->ir_flags & IFF_MULTICAST))
                    continue;
    
                interface_matches++;
                ir->ir_interface = ifindex;
                strncpyS (ir->ir_name, IF_NAMESIZE, ifa->ifa_name, _TRUNCATE);
                if (1 == interface_matches) {
                    memcpy (&ir->ir_addr, ifa->ifa_addr, sockaddrLen (ifa->ifa_addr));
                } else {
    /* one of many addresses, leave address undetermined. */
                    memset (&ir->ir_addr, 0, sizeof (struct sockaddr_storage));
                }
                continue;
            }
        }
    
        if (0 == interface_matches) {
            setError (error,
                     ZmqPGM_ERROR_DOMAIN_IF,
                     ZmqPGM_ERROR_NODEV,
                     ZmqPGM_TR("No matching non-loopback and multicast capable network "
                       "interface %s%s%s"),
                     ifname ? "\"" : "", ifname ? ifname : "(null)", ifname ? "\"" : "");
            freeifaddrs (ifap);
            if (NULL != error)
                ZmqPGM_LOG_DEBUG ("parse_interface() failed: %s",
                  (*error)->message.ndata());
            return false;
        }
    
    #ifdef IF_DEBUG
        {
            [[maybe_unused]] char s[InterfaceTextSize];
            ZmqPGM_LOG_DEBUG ("parse_interface (\"%s\") evaluted as { %s }.",
                ifname, interface_req_to_string (ir, s, sizeof (s)));
        }
    #endif
        freeifaddrs (ifap);
        return true;
    #include <net/if.h>
    ✓ • 0ms

## Activity

    $ tail -6 /tmp/pgm-memory-build.log; cat /sys/class/net/lo/ifindex; ls /sys/class/net; sed -n '680,730p;750,789p' zmq_pgm/src/ZmqPGMIF.cc; rg -n 'ifaddrs|if_nametoindex|nameToIndex' zmq_pgm/src/ZmqPGMIF.cc; ls -l build/mq/bin/ZiPlatformTest; ls -l /tmp/ZiIf-win.*; git diff -- zpkt/itest/zpktlooptest.cc
    [36/44] Linking CXX executable bin/ZiPlatformTest
    [37/44] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMTx.cc.o
    [38/44] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMTxWindow.cc.o
    [39/44] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMVersion.cc.o
    [40/44] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMWsaError.cc.o
    [41/44] Linking CXX shared module zmq_pgm/src/libZmqPGM.so
    1
    docker0
    enp39s0
    lo
    tailscale0
                if (!inetLnaof (&lna, &in_addr, &netmask) &&
                    is_in_net (&ifaddr, &in_addr, &netmask))
                {
                    if (!has_valid_if_name) {
                        ZmqPGM_WARN (ZmqPGM_TR(
                          "Skipping matching network device %s that fails "
                          "reverse interface name lookup."), ir->ir_name);
                        goto skip_inet_network;
                    }
                    strncpyS (ir->ir_name, IF_NAMESIZE, ifa->ifa_name, _TRUNCATE);
                    ir->ir_flags = ifa->ifa_flags;
                    if (ir->ir_flags & IFF_LOOPBACK) {
                        ZmqPGM_WARN (ZmqPGM_TR(
                          "Skipping matching loopback network device %s."),
                          ir->ir_name);
                        goto skip_inet_network;
                    }
                    if (!(ir->ir_flags & IFF_MULTICAST)) {
                        ZmqPGM_WARN (ZmqPGM_TR(
                          "Skipping matching non-multicast capable network "
                          "device %s."), ir->ir_name);
                        goto skip_inet_network;
                    }
    
    /* check for multiple interfaces on same network */
                    if (interface_matches++) {
                        char saddr[INET_ADDRSTRLEN];
                        setError (error,
                                 ZmqPGM_ERROR_DOMAIN_IF,
                                 ZmqPGM_ERROR_NOTUNIQ,
                                 ZmqPGM_TR("Multiple interfaces found with "
                                   "network address %s."),
                                 inetNtop (AF_INET, &in_addr, saddr,
                                   sizeof(saddr)));
                        freeifaddrs (ifap);
                        if (NULL != error)
                            ZmqPGM_LOG_DEBUG ("parse_interface() failed: %s",
                              (*error)->message.ndata());
                        return false;
                    }
    
                    ir->ir_interface = ifindex;
                    memcpy (&ir->ir_addr, ifa->ifa_addr, sockaddrLen (ifa->ifa_addr));
                    continue;
                }
            }
            if (check_inet6_network && ifa->ifa_netmask &&
                AF_INET6 == ifa->ifa_addr->sa_family &&
    /* no specified scope or matching scope */
                (    0 == sa6_addr.sin6_scope_id ||
                ((struct sockaddr_in6*)ifa->ifa_addr)->sin6_scope_id ==
                    if (ir->ir_flags & IFF_LOOPBACK) {
                        ZmqPGM_WARN (ZmqPGM_TR(
                          "Skipping matching loopback network device %s."),
                          ir->ir_name);
                        goto skip_inet_network;
                    }
                    if (!(ir->ir_flags & IFF_MULTICAST)) {
                        ZmqPGM_WARN (ZmqPGM_TR(
                          "Skipping matching non-multicast capable network "
                          "device %s."), ir->ir_name);
                        goto skip_inet_network;
                    }
    
    /* check for multiple interfaces on same network */
                    if (interface_matches++) {
                        char saddr[INET6_ADDRSTRLEN];
                        sockaddrNtop ((struct sockaddr*)&sa6_addr, saddr,
                          sizeof (saddr));
                        setError (error,
                                   ZmqPGM_ERROR_DOMAIN_IF,
                                   ZmqPGM_ERROR_NOTUNIQ,
                                   ZmqPGM_TR("Multiple interfaces found with "
                                 "network address %s."),
                                   saddr);
                        freeifaddrs (ifap);
                        if (NULL != error)
                            ZmqPGM_LOG_DEBUG ("parse_interface() failed: %s",
                              (*error)->message.ndata());
                        return false;
                    }
    
                    ir->ir_interface = ifindex;
                    memcpy (&ir->ir_addr, ifa->ifa_addr, sockaddrLen (ifa->ifa_addr));
                    continue;
                }
            }
    skip_inet_network:
    
    /* check interface name */
            if (check_ifname)
    221:    struct ifaddrs *ifap, *ifa;
    241:          ZiIf::nameToIndex(ifa->ifa_name);
    273:    freeifaddrs (ifap);
    380: * We could use ZiIf::nameToIndex() but we might as well check that the interface is
    403:    struct ifaddrs *ifap, *ifa;
    570:    check_ifname = ZiIf::nameToIndex(ifname) != 0;
    619:        const unsigned ifindex = ZiIf::nameToIndex(ifa->ifa_name);
    651:                    freeifaddrs (ifap);
    714:                    freeifaddrs (ifap);
    774:                    freeifaddrs (ifap);
    822:        freeifaddrs (ifap);
    836:    freeifaddrs (ifap);
    -rwxrwxr-x 1 ubuntu ubuntu 167192 Dec 22 12:39 build/mq/bin/ZiPlatformTest
    -rwxrwxr-x 1 ubuntu ubuntu 93880 Dec 22 12:38 /tmp/ZiIf-win.dll
    -rw-rw-r-- 1 ubuntu ubuntu  1251 Dec 22 12:38 /tmp/ZiIf-win.o
    diff --git a/zpkt/itest/zpktlooptest.cc b/zpkt/itest/zpktlooptest.cc
    index 8f1e38a79..46ba481d1 100644
    --- a/zpkt/itest/zpktlooptest.cc
    +++ b/zpkt/itest/zpktlooptest.cc
    @@ -15,6 +15,7 @@
    
     #include <zof/ZuTestUtil.hh>
    
    +#include <zof/ZiIf.hh>
     #include <zof/ZiPlatform.hh>
    
     #include "zpktlog.hh"
    @@ -58,7 +59,7 @@ static void testProcesses()
       auto parent = mkdtemp(directory.data());
       ZuCheckRT(!!parent, log_("private fixture artifact parent created"));
       if (!parent) return;
    -  auto beforeA = if_nametoindex("zpktp0"), beforeB = if_nametoindex("zpktp1");
    +  auto beforeA = ZiIf::nameToIndex("zpktp0"), beforeB = ZiIf::nameToIndex("zpktp1");
       const char *modes[] = {"wait", "spin", "ll"};
       const char *payloads[] = {"1472", "129", "128"};
       for (unsigned i = 0; i < 3; ++i) {
    @@ -74,7 +75,7 @@ static void testProcesses()
         contains(server, "PASS role=server packets=32 completions=32") &&
         contains(state, "fixture_exit=0"),
         log_(modes[i], " separate processes verify all payloads and kernel completions"));
    -    ZuCheckRT(if_nametoindex("zpktp0") == beforeA && if_nametoindex("zpktp1") == beforeB,
    +    ZuCheckRT(ZiIf::nameToIndex("zpktp0") == beforeA && ZiIf::nameToIndex("zpktp1") == beforeB,
         log_(modes[i], " namespace cleanup preserves the caller's interfaces"));
       }
       Zi::Path output, server;
    ✓ • 0ms

## Activity

    $ python3 - <<'PY'
        from pathlib import Path
        import re
        for d in ['zpkt/itest','zmq_pgm/src']:
         for p in Path(d).glob('*.cc'):
          s=p.read_text()
          if 'if_nametoindex' not in s: continue
          s=s.replace('if_nametoindex','ZiIf::nameToIndex')
          s=re.sub(r'(?m)^(#include <zof/Zi|#include ")',r'#include <zof/ZiIf.hh>\n\1',s,count=1)
          assert 'ZiIf.hh' in s,p
          s=s.replace('ip.resolve(ifname)','ip.resolve(ZuCSpan{ifname, strlen(ifname)})').replace('ip.resolve(group)','ip.resolve(text)')
          p.write_text(s)
        PY
        export ZPROVE_JS="$PWD/deps/pnpm/zverify/pnpm-274853ba902d433fd557/node_modules/zprove/bin/zprove.js"; cmake --build build/mq --target zmq_pgm-unit-tests ZiPlatformTest -j6 > /tmp/pgm-memory-build.log 2>&1; status=$?; tail -18 /tmp/pgm-memory-build.log; exit $status
    [26/44] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMRecv.cc.o
    [27/44] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMReedSolomon.cc.o
    [28/44] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMReceiver.cc.o
    [29/44] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMSockaddr.cc.o
    [30/44] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMRx.cc.o
    [31/44] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMRxWindow.cc.o
    [32/44] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMSocket.cc.o
    [33/44] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMTSI.cc.o
    [34/44] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMTimer.cc.o
    [35/44] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMSource.cc.o
    [36/44] Linking CXX executable bin/ZiPlatformTest
    [37/44] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMTx.cc.o
    [38/44] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMTxWindow.cc.o
    [39/44] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMVersion.cc.o
    [40/44] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMWsaError.cc.o
    [41/44] Linking CXX shared module zmq_pgm/src/libZmqPGM.so
    [42/44] Building CXX object zmq_pgm/test/CMakeFiles/ZmqPGMTest.dir/ZmqPGMTest.cc.o
    [43/44] Linking CXX executable bin/ZmqPGMTest
    ✓ • 50.37s

## Activity

    $ tail -5 /tmp/pgm-memory-build.log; ctest --test-dir build/mq -R '^zmq_pgm-unit$' --output-on-failure | tail -28; python3 -c 'import socket;print(socket.if_nametoindex("lo"))'
    [39/44] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMVersion.cc.o
    [40/44] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMWsaError.cc.o
    [41/44] Linking CXX shared module zmq_pgm/src/libZmqPGM.so
    [42/44] Building CXX object zmq_pgm/test/CMakeFiles/ZmqPGMTest.dir/ZmqPGMTest.cc.o
    [43/44] Linking CXX executable bin/ZmqPGMTest
    Errors while running CTest
    # Subtest: providerRegistrationFailure
    not ok 5 - providerRegistrationFailure
    # Subtest: scratchFallback
    Dubious, test returned 4 (wstat 1024, 0x400)
    Failed 4/6 subtests
    
    Test Summary Report
    -------------------
    /home/ubuntu/src/z/build/mq/ZTestPrograms/zmq_pgm-unit-tests/ZmqPGMTest (Wstat: 1024 (exited 4) Tests: 6 Failed: 4)
      Failed tests:  2-5
      Non-zero exit status: 4
    Files=1, Tests=6, 74ms wallclock (16ms usr + 4ms sys = 20ms CPU)
    Result: FAIL
    CMake Error at /home/ubuntu/src/z/cmake/RunZprove.cmake:29 (message):
      zprove exited with status 1
    
    
    
    
    0% tests passed, 1 tests failed out of 1
    
    Label Time Summary:
    zmq_pgm-unit    =   0.21 sec*proc (1 test)
    
    Total Test time (real) =   0.22 sec
    
    The following tests FAILED:
          2 - zmq_pgm-unit (Failed)                             zmq_pgm-unit
    1
    ✓ • 137ms

## Activity

    $ ZMQ_MODULE=$PWD/build/mq/zmq_pgm/src/libZmqPGM.so build/mq/bin/ZmqPGMTest 2>&1 | head -55; python3 -c 'import socket;print(socket.socket(socket.AF_INET,socket.SOCK_DGRAM))'; sed -n '68,138p' zmq_pgm/test/ZmqPGMTest.cc; rg -n 'TEST|Z_TEST' build/mq-provider/CMakeCache.txt | head -16
    TAP version 14
    1..6
    # Subtest: invalidConfig
        1..2
        ok 1 - !hub.init(cf, &mx, {})
        ok 2 - rejected
    ok 1 - invalidConfig
    # Subtest: lifecycle
        1..11
        ok 1 - !a.init(cf, &mx, {})
        ok 2 - !a.init(cf, &mx, {})
        ok 3 - !a.init(cf, &mx, {})
        not ok 4 - a.init(cf, &mx, {})
        ok 5 - !late.init(cf, &mx, {})
        not ok 6 - b.init(cf, &mx, {})
        ok 7 - !mx.alloc().is<ZeException>()
        ok 8 - !late.init(cf, &mx, {})
        ok 9 - mx.start()
        not ok 10 - a.start() && b.start()
        ok 11 - b.alloc()
    not ok 2 - lifecycle
    # Subtest: multicast
        not ok 1 - sender.init(cf, &mx, {})
        1..1
    not ok 3 - multicast
    # Subtest: providerBindFailure
        1..4
        not ok 1 - fd >= 0 && !bind(fd, reinterpret_cast<sockaddr *>(&local), sizeof(local))
        not ok 2 - hub.init(cf, &mx, {}) && mx.start()
        ok 3 - !started
        ok 4 - mx.stop()
    not ok 4 - providerBindFailure
    # Subtest: providerRegistrationFailure
        1..3
        not ok 1 - hub.init(cf, &mx, {}) && mx.start()
        not ok 2 - !started && refused
        ok 3 - mx.stop()
    not ok 5 - providerRegistrationFailure
    # Subtest: scratchFallback
        1..2
        ok 1 - scratch.data()[0] + scratch.data()[size - 1] == 3
        ok 2 - self->allocHeap() == before + 1
    ok 6 - scratchFallback
    Traceback (most recent call last):
      File "<string>", line 1, in <module>
        import socket;print(socket.socket(socket.AF_INET,socket.SOCK_DGRAM))
                            ~~~~~~~~~~~~~^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^
      File "/usr/lib/python3.14/socket.py", line 236, in __init__
        _socket.socket.__init__(self, family, type, proto, fileno)
        ~~~~~~~~~~~~~~~~~~~~~~~^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^
    PermissionError: [Errno 1] Operation not permitted
    static void lifecycle()
    {
      ZuTestScope(lifecycle);
      ZiMultiplex mx{ZmqTest::params()};
      Hub a, b, late;
      auto [length, node] = config();
      HubCf cf{.module = getenv("ZMQ_MODULE"), .protocolCf = node};
      cf.rx = "ioTx";
      ZuCheck(!a.init(cf, &mx, {}));
      cf.rx = "missing";
      ZuCheck(!a.init(cf, &mx, {}));
      cf.rx = cf.tx;
      ZuCheck(!a.init(cf, &mx, {}));
      cf.rx = "mqRx";
      ZuCheck(a.init(cf, &mx, {}));
      ZuCheck(!late.init(cf, &mx, {}));
      cf.rx = "rxB";
      cf.tx = "txB";
      ZuCheck(b.init(cf, &mx, {}));
      ZuCheck(!mx.alloc().is<ZeException>());
      ZuCheck(!late.init(cf, &mx, {}));
      ZuCheck(mx.start());
      ZuCheck(a.start() && b.start());
      ZmqTest::close(a);
      ZuCheck(b.alloc());
      ZmqTest::close(b);
      mx.stop();
    }
    
    static void multicast()
    {
      ZuTestScopeRT(multicast);
      ZiMultiplex mx{ZmqTest::params()};
      ZmSemaphore received;
      Hub sender, receiver;
      auto [length, node] = config();
      HubCf cf{.module = getenv("ZMQ_MODULE"), .protocolCf = node};
      HubHandler handler;
      handler.routeFn = [](Hub *hub, RxMsg *msg, ZuSpan<uint8_t>) {
        msg->feed = hub->findFeed("prices");
        msg->topic = msg->feed->findTopic("IBM");
      };
      handler.dataFn = [&received](Sub *, RxMsg *msg, ZuSpan<uint8_t>) {
        if (msg->buf->cspan() == "IBM 123.45") received.post();
      };
      ZuCheckRT(sender.init(cf, &mx, {}), return);
      cf.rx = "rxB";
      cf.tx = "txB";
      ZuCheckRT(receiver.init(cf, &mx, ZuMv(handler)), return);
      auto feed = sender.addFeed("prices");
      auto topic = feed->addTopic("IBM");
      sender.publish(feed);
      auto prices = receiver.addFeed("prices");
      receiver.subscribe(prices, prices->addTopic("IBM"));
      ZuCheckRT(mx.start(), return);
      bool rx = receiver.start();
      bool tx = rx && sender.start();
      ZuCheckRT(rx && tx);
      if (tx) {
        auto stream = sender.send(feed, topic, {});
        stream << "IBM 123.45";
        ZuCheckRT(stream.flush() && !received.timedwait(Zm::now(5)));
        ZmqTest::close(sender);
      }
      if (rx) ZmqTest::close(receiver);
      ZuCheckRT(mx.stop());
    }
    
    static void providerBindFailure()
    {
      ZuTestScope(providerBindFailure);
    362:Z_ITEST_MODULES:STRING=mq_pgm
    383:Z_TEST_MODULES:STRING=
    458:CMAKE_CTEST_COMMAND:INTERNAL=/usr/bin/ctest
    ✓ • 38ms

## Activity

    $ ctest --test-dir build/mq -R '^zmq_pgm-unit$' --output-on-failure
    Test project /home/ubuntu/src/z/build/mq
        Start 2: zmq_pgm-unit
    1/1 Test #2: zmq_pgm-unit .....................   Passed    0.20 sec
    
    100% tests passed, 0 tests failed out of 1
    
    Label Time Summary:
    zmq_pgm-unit    =   0.20 sec*proc (1 test)
    
    Total Test time (real) =   0.20 sec
    ✓ • 65ms

## Assistant

`ZiIf::nameToIndex` now builds on Linux and cross-links against Windows IP Helper with MinGW. The PGM suite passed with socket access. I’ll add a direct lookup test and run PGM again with a named interface so it exercises the new path.

## Activity

    $ for f in /sys/class/net/*; do echo "$f" "$(cat "$f/flags")" "$(cat "$f/operstate")"; done; rg -n 'test|build' docs/testing.md | head -18; rg -n 'Zmq.PGM.IfAddr|PGM_NETDB|GetNetByName|ZmqPGMMem|NameToIndex' zmq_pgm/PROVENANCE.md; rg -n 'IFNAMSIZ|ifreq|if_name|if_index|IFF_|IF_NAME' zpkt/itest/{zpktmlx_test,zpktdkfixture,zpktdkpackettest,zpktsf_test,zpktlooptest}.cc; head -28 zmq_pgm/src/ZmqPGMEngine.cc; sed -n '492,568p' zmq_pgm/src/ZmqPGMIF.cc; rg 'ZmqPGMGetNetByName|ZmqPGMMem|ZmqPGMNameToIndex' -g'!arc/**' -g'!**/ext/**' | head
    /sys/class/net/docker0 0x1003 down
    /sys/class/net/enp39s0 0x1003 up
    /sys/class/net/lo 0x9 unknown
    /sys/class/net/tailscale0 0x1091 unknown
    3:See [dependencies.md](dependencies.md) for build requirements and optional test
    8:| `test/` | Unit tests and Z-to-Z integration tests | `--test-modules` | `Z_TEST_MODULES` |
    9:| `itest/` | Interoperability tests against independent implementations | `--itest-modules` | `Z_ITEST_MODULES` |
    10:| `interop/` | External peer tooling used by `itest/` | `--interop-modules` | `Z_INTEROP_MODULES` |
    13:Keep Z-to-Z tests in `test/` even when they use multiple processes or real
    14:network traffic. Reserve `itest/` for interoperability. Declare required
    15:peer tooling as a dependency of the interoperability test. CMake uses the
    16:`unit` label suffix for all of `test/`, including Z-to-Z tests.
    18:Run `pnpm --dir tools/zverify test` for the Node.js Vitest suites. See the
    19:[Node.js guide](node.md#tests-and-lint) for installing dependencies and linting.
    30:For a build environment that pins the runner, provision Z's locked release:
    45:make test
    46:make itest
    50:are available. `./zconfig.sh -h` lists all switches. Plain `make` builds production
    52:by default. `make test` runs the enabled modules' unit suites in order and
    54:suite with all selected test programs. zprove schedules them, reads TAP from
    56:`make itest` runs the same unit and Z-to-Z tests first, followed by the
    58:Run `make test` or `make itest` in a module directory to select that module.
    30:| `mem.c` | `ZmqPGMMem.cc` |
    39:| `getnetbyname.c` | `ZmqPGMGetNetByName.cc` |
    44:| `nametoindex.c` | `ZmqPGMNameToIndex.cc` |
    74:| `include/impl/getnetbyname.h` | `ZmqPGMGetNetByName_.hh` |
    85:| `include/impl/mem.h` | `ZmqPGMMem_.hh` |
    87:| `include/impl/nametoindex.h` | `ZmqPGMNameToIndex_.hh` |
    109:| `include/pgm/mem.h` | `ZmqPGMMem.hh` |
    zpkt/itest/zpktdkpackettest.cc:90:    info->if_index = flowIndex;
    zpkt/itest/zpktsf_test.cc:158:    ifreq request{};
    zpkt/itest/zpktsf_test.cc:181:    ifreq request{};
    zpkt/itest/zpktmlx_test.cc:144:    ifreq request{};
    zpkt/itest/zpktmlx_test.cc:167:    ifreq request{};
    /* vim:ts=8:sts=8:sw=4:noai:noexpandtab
     *
     * PGM engine environment, i.e. bare minimum to get anything running.
     * - WinSock on Windows,
     * - Thread API to detect #cores,
     * - Logging API for global lock and debug flags,
     * - Memory API for debug flags,
     * - PRNG API for global lock on global generator,
     * - Timing API for calibration, device locking as appropriate,
     * - PGM protocol# resolution,
     * - Lock on global list of PGM sockets.
     *
     * Copyright (c) 2006-2011 Miru Limited.
     *
     * This library is free software; you can redistribute it and/or
     * modify it under the terms of the GNU Lesser General Public
     * License as published by the Free Software Foundation; either
     * version 2.1 of the License, or (at your option) any later version.
     *
     * This library is distributed in the hope that it will be useful,
     * but WITHOUT ANY WARRANTY; without even the implied warranty of
     * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
     * Lesser General Public License for more details.
     *
     * You should have received a copy of the GNU Lesser General Public
     * License along with this library; if not, write to the Free Software
     * Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
     */
    
    /* numeric host with scope id, e.g. abcd::1%eth0 */
        if (!check_addr)
        {
            char errbuf[1024];
            struct addrinfo hints = {
                .ai_flags    = AI_ADDRCONFIG | AI_NUMERICHOST,
                  /* AI_V4MAPPED is unhelpful */
                .ai_family    = family,
                .ai_socktype    = SOCK_STREAM,
                  /* not really, SOCK_RAW */
                .ai_protocol    = IPPROTO_TCP,
                  /* not really, IPPROTO_PGM */
            }, *res;
            const int eai = getaddrinfo (ifname, NULL, &hints, &res);
            switch (eai) {
            case 0:
                if (AF_INET == res->ai_family &&
                    IN_MULTICAST(ZuBE<uint32_t> (((struct sockaddr_in*)(
                      res->ai_addr))->sin_addr.s_addr)))
                {
                    setError (error,
                             ZmqPGM_ERROR_DOMAIN_IF,
                             ZmqPGM_ERROR_XDEV,
                             ZmqPGM_TR("Expecting interface address, found IPv4 "
                               "multicast address %s%s%s"),
                             ifname ? "\"" : "", ifname ? ifname :
                               "(null)", ifname ? "\"" : "");
                    freeaddrinfo (res);
                    if (NULL != error)
                        ZmqPGM_LOG_DEBUG ("parse_interface() failed: %s",
                          (*error)->message.ndata());
                    return false;
                }
                else if (AF_INET6 == res->ai_family &&
                     IN6_IS_ADDR_MULTICAST(&((struct
                       sockaddr_in6*)res->ai_addr)->sin6_addr))
                {
                    setError (error,
                             ZmqPGM_ERROR_DOMAIN_IF,
                             ZmqPGM_ERROR_XDEV,
                             ZmqPGM_TR("Expecting interface address, found IPv6 "
                               "multicast address %s%s%s"),
                             ifname ? "\"" : "", ifname ? ifname :
                               "(null)", ifname ? "\"" : "");
                    freeaddrinfo (res);
                    if (NULL != error)
                        ZmqPGM_LOG_DEBUG ("parse_interface() failed: %s",
                          (*error)->message.ndata());
                    return false;
                }
    
                memcpy (addr, res->ai_addr, sockaddrLen (res->ai_addr));
                freeaddrinfo (res);
                check_addr = true;
                break;
    
    #if defined(EAI_NODATA) && EAI_NODATA != EAI_NONAME
            case EAI_NODATA:
    #endif
            case EAI_NONAME:
                break;
    
            default:
                setError (error,
                         ZmqPGM_ERROR_DOMAIN_IF,
                         errorFromEaiErrno (eai, errno),
                         ZmqPGM_TR("Numeric host resolution: %s(%d)"),
                         gaiStrerrorS (errbuf, sizeof (errbuf), eai),
                         eai);
                if (NULL != error)
                    ZmqPGM_LOG_DEBUG ("parse_interface() failed: %s",
                      (*error)->message.ndata());
                return false;
            }
        }
    
    zmq_pgm/PROVENANCE.md:| `mem.c` | `ZmqPGMMem.cc` |
    zmq_pgm/PROVENANCE.md:| `getnetbyname.c` | `ZmqPGMGetNetByName.cc` |
    zmq_pgm/PROVENANCE.md:| `nametoindex.c` | `ZmqPGMNameToIndex.cc` |
    zmq_pgm/PROVENANCE.md:| `include/impl/getnetbyname.h` | `ZmqPGMGetNetByName_.hh` |
    zmq_pgm/PROVENANCE.md:| `include/impl/mem.h` | `ZmqPGMMem_.hh` |
    zmq_pgm/PROVENANCE.md:| `include/impl/nametoindex.h` | `ZmqPGMNameToIndex_.hh` |
    zmq_pgm/PROVENANCE.md:| `include/pgm/mem.h` | `ZmqPGMMem.hh` |
    ✓ • 0ms

## Activity

    $ tail -12 /tmp/pgm-memory-build.log; rg 'ZmBlock|resolve' zi/src/ZiIP.cc | head; head -25 zpkt/itest/zpktdkfixture.cc; head -28 zpkt/itest/zpktsf_test.cc; git diff --check; sed -n '610,660p' zmq_pgm/src/ZmqPGMIF.cc; head -20 zmq_pgm/src/ZmqPGMGetIfAddrs.cc; rg -n 'ZmHeap|ZiIf|ZiIP' arc/zmq/index.md; rg -n 'ZmqPGMMem|NameToIndex|GetNetByName' zmq_pgm/PROVENANCE.md; ls build/mq/include/zof/ZuTestUtil.hh; cat build/mq-provider/ZMakeTests/*unit* 2>/dev/null | head; which clang++
    ninja: warning: premature end of file; recovering
    [1/44] Building CXX object zi/src/CMakeFiles/Zi.dir/ZiIf.cc.o
    [2/44] Linking CXX shared library zi/src/libZi-0.1.0.so
    [3/44] Linking CXX shared library zmq/src/libZmq-0.1.0.so
    [4/44] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMError.cc.o
    [5/44] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMCPU.cc.o
    [6/44] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMChecksum.cc.o
    [7/44] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMEngine.cc.o
    int ZiIP::resolve_(Zi::Hostname host, ZeError *e)
      // ZmBlock waits for the resolver completion while the result storage is live.
      bool ok = ZmBlock<bool>{}([this, host = ZuMv(host), &error](auto wake) mutable {
        ZiResolver::resolve(ZuMv(host),
      // ZmBlock waits for the resolver completion while the result storage is live.
      bool ok = ZmBlock<bool>{}([this, &name, &error](auto wake) {
    //  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
    //  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2
    
    // (c) Copyright 2026 Huw Rogers
    // This code is licensed by the MIT license (see LICENSE for details)
    
    #include <errno.h>
    #include <fcntl.h>
    #include <sched.h>
    #include <sys/wait.h>
    #include <iostream>
    #include <stdlib.h>
    #include <string.h>
    #include <unistd.h>
    
    #include <rte_dev.h>
    #include <rte_errno.h>
    #include <rte_eth_ring.h>
    #include <rte_ethdev.h>
    #include <rte_mbuf.h>
    #include <rte_ring.h>
    
    #include <zof/ZmAssert.hh>
    
    #include <zof/ZtScratch.hh>
    //  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
    //  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2
    
    // (c) Copyright 2026 Huw Rogers
    // This code is licensed by the MIT license (see LICENSE for details)
    
    #include <arpa/inet.h>
    #include <fcntl.h>
    #include <linux/if_ether.h>
    #include <linux/if_packet.h>
    #include <net/if.h>
    #include <poll.h>
    #include <sched.h>
    #include <stdlib.h>
    #include <string.h>
    #include <sys/ioctl.h>
    #include <sys/stat.h>
    #include <time.h>
    #include <unistd.h>
    
    #include <iostream>
    
    #include <zof/ZuTestUtil.hh>
    
    #include <zof/ZmAtomic.hh>
    #include <zof/ZmBlock.hh>
    #include <zof/ZmSemaphore.hh>
    #include <zof/ZmTime.hh>
            default:
                continue;
            }
    
            if (namedIndex && strcmp(ifname, ifa->ifa_name)) continue;
            const unsigned ifindex = namedIndex ? namedIndex : ZiIf::nameToIndex(ifa->ifa_name);
    /* Some faulty systems may fail, handle this situation without raising an assertion. */
            const bool has_valid_if_name = (ifindex > 0);
    
            if (check_addr && !sockaddrCmp(ifa->ifa_addr, reinterpret_cast<sockaddr *>(addr))) {
                if (!has_valid_if_name)
                    ZmqPGM_WARN (ZmqPGM_TR(
                      "Interface %s does not resolve to an interface "
                      "index, multicast traffic will follow the "
                      "systems routing table and may appear on a "
                      "different network than specified."),
                      ir->ir_name);
                strncpyS (ir->ir_name, IF_NAMESIZE, ifa->ifa_name,
                  _TRUNCATE);
                ir->ir_flags = ifa->ifa_flags;
                if (ir->ir_flags & IFF_LOOPBACK)
                    ZmqPGM_WARN (ZmqPGM_TR(
                      "Interface %s reports as a loopback device."),
                      ir->ir_name);
                if (!(ir->ir_flags & IFF_MULTICAST))
                    ZmqPGM_WARN (ZmqPGM_TR(
                      "Interface %s reports as a non-multicast "
                      "capable device."), ir->ir_name);
                ir->ir_interface = ifindex;
                memcpy (&ir->ir_addr, ifa->ifa_addr,
                  sockaddrLen (ifa->ifa_addr));
                freeifaddrs (ifap);
    #ifdef IF_DEBUG
                {
                    [[maybe_unused]] char s[InterfaceTextSize];
                    ZmqPGM_LOG_DEBUG
                      ("parse_interface (\"%s\") evaluated as { %s "
                      "}.",
                        ifname, interface_req_to_string (ir, s,
                          sizeof (s)));
                }
    #endif
                return true;
            }
    
    /* check network address */
            if (check_inet_network && ifa->ifa_netmask &&
                AF_INET == ifa->ifa_addr->sa_family)
            {
                const struct in_addr ifaddr  = { .s_addr =
                  ZuBE<uint32_t> (((struct sockaddr_in*)ifa->ifa_addr)->sin_addr.s_addr)
    /* vim:ts=8:sts=8:sw=4:noai:noexpandtab
     *
     * Linux network interface enumeration.
     *
     * Copyright (c) 2006-2011 Miru Limited.
     *
     * This library is free software; you can redistribute it and/or
     * modify it under the terms of the GNU Lesser General Public
     * License as published by the Free Software Foundation; either
     * version 2.1 of the License, or (at your option) any later version.
     *
     * This library is distributed in the hope that it will be useful,
     * but WITHOUT ANY WARRANTY; without even the implied warranty of
     * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
     * Lesser General Public License for more details.
     *
     * You should have received a copy of the GNU Lesser General Public
     * License along with this library; if not, write to the Free Software
     * Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
     */
    30:| `mem.c` | `ZmqPGMMem.cc` |
    39:| `getnetbyname.c` | `ZmqPGMGetNetByName.cc` |
    44:| `nametoindex.c` | `ZmqPGMNameToIndex.cc` |
    74:| `include/impl/getnetbyname.h` | `ZmqPGMGetNetByName_.hh` |
    85:| `include/impl/mem.h` | `ZmqPGMMem_.hh` |
    87:| `include/impl/nametoindex.h` | `ZmqPGMNameToIndex_.hh` |
    109:| `include/pgm/mem.h` | `ZmqPGMMem.hh` |
    build/mq/include/zof/ZuTestUtil.hh
    set(source_root [==[/home/ubuntu/src/z]==])
    set(binary_dir [==[/home/ubuntu/src/z/build/mq-provider/bin]==])
    set(node [==[/usr/bin/node]==])
    set(runner [==[/home/ubuntu/src/z/deps/pnpm/zverify/pnpm-274853ba902d433fd557/node_modules/zprove/bin/zprove.js]==])
    set(asan [==[]==])
    list(APPEND emitters [==[/home/ubuntu/src/z/build/mq-provider/bin/ZmqHubTest]==])
    list(APPEND test_path [==[/home/ubuntu/.local/share/pnpm/bin]==])
    list(APPEND test_path [==[/home/ubuntu/.local/share/pnpm]==])
    list(APPEND test_path [==[/home/ubuntu/.local/bin]==])
    list(APPEND test_path [==[/home/ubuntu/src/z/deps/bin]==])
    /usr/bin/clang++
    ✓ • 0ms

## Activity

    $ cat build/clang-io-result-asan/CMakeCache.txt | grep -E 'CMAKE_CXX_COMPILER:|Z_(TEST|ITEST|COMPONENTS)' | head; ls build/mq-provider/ZMakeTests/*pkt*; rg -n 'Zpkt.*Test' zpkt/test/CMakeLists.txt | head; head -32 zmq_pgm/src/ZmqPGMIndexToAddr.cc | tail -8; sed -n '22,36p' zpkt/itest/zpktdkfixture.cc; tail -3 /tmp/pgm-memory-build.log; cat arc/zmq/009*/index.md
    CMAKE_CXX_COMPILER:STRING=/usr/bin/clang++
    Z_COMPONENTS:STRING=utcp;pkt_afp;pkt_xdp
    Z_TEST_MODULES:STRING=zpkt;zutcp
    ls: cannot access 'build/mq-provider/ZMakeTests/*pkt*': No such file or directory
    9:    add_library("${target}" MODULE EXCLUDE_FROM_ALL ZpktTestPlugin.cc)
    19:z_add_unit_tests(LIBRARIES Zpkt TESTS ZpktEnvTest)
    20:target_compile_definitions(ZpktEnvTest PRIVATE Zpkt_TEST_MODULE_DIR="$<TARGET_FILE_DIR:ZpktTestPlugin>")
    21:add_dependencies(ZpktEnvTest ZpktTestPlugin ZpktNullPlugin ZpktThrowPlugin ZpktInitFailPlugin ZpktNoFactory)
    24:  z_add_unit_tests(LIBRARIES ZpktAfpCore Zpkt TESTS ZpktAfpPoolTest)
    25:  target_include_directories(ZpktAfpPoolTest PRIVATE ../afp)
    26:  target_link_options(ZpktAfpPoolTest PRIVATE LINKER:--wrap=posix_memalign)
    27:  z_add_unit_test(ZpktAfpInstanceTest ../afp/ZpktAfp.cc)
    28:  target_include_directories(ZpktAfpInstanceTest PRIVATE ../afp)
    29:  target_link_libraries(ZpktAfpInstanceTest PRIVATE ZpktAfpCore Zpkt)
     * Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
     */
    
    #include <zof/ZiIf.hh>
    #include "ZmqPGMI18n_.hh"
    #include "ZmqPGMFramework_.hh"
    
    namespace Zmq::PGMImpl {
    
    #include <zof/ZmAssert.hh>
    
    #include <zof/ZtScratch.hh>
    
    #include <zof/ZiIf.hh>
    #include <zof/ZiFile.hh>
    
    #include <zof/ZpktDpdkPool.hh>
    
    #include "zpktdkfixture.hh"
    #include "ZpktTestCf.hh"
    
    namespace ZpktDpdkTest {
    
    [16/44] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMInetLnaOf.cc.o
    [17/44] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMIndexToName.cc.o
    [18/44] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMMessages.cc.o
    # 009 · OpenPGM build configuration
    
    Removed the configuration template, 35 guarded includes and unused
    build flags. The [module build](../../../zmq_pgm/src/CMakeLists.txt)
    passes the GNU `strerror_r` signature check to the compiler as a single
    private definition. The independent OpenPGM peer keeps its own configuration.
    
    The initial cleanup retained the checks for `alloca.h`, `getifaddrs` and
    `getnetent`. Concurrent changes removed their consumers and the checks.
    
    Rebuilt the combined changes in `build/mq`. All six `zmq_pgm-unit` cases
    passed with local socket access. The generated Ninja build no longer
    references the configuration header.
    ✓ • 0ms

## Activity

    $ x86_64-w64-mingw32-g++ -std=gnu++23 -Wno-non-template-friend -D_WIN32_WINNT=0x0A00 -DUNICODE -D_UNICODE -Ibuild/mq/include -I/tmp/z-raw-win-headers.nebMbG -c zi/test/ZiPlatformTest.cc -o /tmp/ZiPlatformTest-win.o > /tmp/ziif-test-win.log 2>&1; result=$?; head -18 /tmp/ziif-test-win.log; exit $result
    In file included from build/mq/include/zof/ZuTest.hh:40,
                     from build/mq/include/zof/ZuTestUtil.hh:25,
                     from zi/test/ZiPlatformTest.cc:9:
    build/mq/include/zof/ZuSpan.hh:310:49: error: expected identifier before ‘this’
      310 |   ZuInline constexpr decltype(auto) operator [](this auto &&self, int64_t i) {
          |                                                 ^~~~
    build/mq/include/zof/ZuSpan.hh:310:49: error: expected ‘,’ or ‘...’ before ‘this’
    build/mq/include/zof/ZuSpan.hh: In member function ‘constexpr decltype(auto) ZuSpan<T_>::operator[](int)’:
    build/mq/include/zof/ZuSpan.hh:311:31: error: ‘self’ was not declared in this scope
      311 |     return ZuFwdLike<decltype(self)>(ZuElemVal(self.m_data[i]));
          |                               ^~~~
    build/mq/include/zof/ZuSpan.hh:311:60: error: ‘i’ was not declared in this scope
      311 |     return ZuFwdLike<decltype(self)>(ZuElemVal(self.m_data[i]));
          |                                                            ^
    In file included from build/mq/include/zof/ZuTest.hh:41:
    build/mq/include/zof/ZuString.hh: At global scope:
    build/mq/include/zof/ZuString.hh:44:32: error: expected identifier before ‘this’
       44 |   constexpr auto &&operator [](this auto &&self, unsigned i) {
    ✗ (1) • 4.78s

## Activity

    $ head -22 /tmp/ziif-test-win.log; git status --short | head -20; git log -1 --oneline; head -25 zmq_pgm/PROVENANCE.md; tail -5 arc/zmq/index.md; rg 'getnetbyname|nametoindex|mem.h|mem.c' zmq_pgm/PROVENANCE.md; rg 'if_nametoindex' zpkt zmq_pgm/src zi/src; rg 'getaddrinfo|freeaddrinfo' zmq_pgm/src/ZmqPGMGSI.cc -C3; cat /tmp/pgm-memory-build.log | tail -5
    In file included from build/mq/include/zof/ZuTest.hh:40,
                     from build/mq/include/zof/ZuTestUtil.hh:25,
                     from zi/test/ZiPlatformTest.cc:9:
    build/mq/include/zof/ZuSpan.hh:310:49: error: expected identifier before ‘this’
      310 |   ZuInline constexpr decltype(auto) operator [](this auto &&self, int64_t i) {
          |                                                 ^~~~
    build/mq/include/zof/ZuSpan.hh:310:49: error: expected ‘,’ or ‘...’ before ‘this’
    build/mq/include/zof/ZuSpan.hh: In member function ‘constexpr decltype(auto) ZuSpan<T_>::operator[](int)’:
    build/mq/include/zof/ZuSpan.hh:311:31: error: ‘self’ was not declared in this scope
      311 |     return ZuFwdLike<decltype(self)>(ZuElemVal(self.m_data[i]));
          |                               ^~~~
    build/mq/include/zof/ZuSpan.hh:311:60: error: ‘i’ was not declared in this scope
      311 |     return ZuFwdLike<decltype(self)>(ZuElemVal(self.m_data[i]));
          |                                                            ^
    In file included from build/mq/include/zof/ZuTest.hh:41:
    build/mq/include/zof/ZuString.hh: At global scope:
    build/mq/include/zof/ZuString.hh:44:32: error: expected identifier before ‘this’
       44 |   constexpr auto &&operator [](this auto &&self, unsigned i) {
          |                                ^~~~
    build/mq/include/zof/ZuString.hh:44:32: error: expected ‘,’ or ‘...’ before ‘this’
    build/mq/include/zof/ZuString.hh: In member function ‘constexpr auto&& ZuString<<anonymous> >::operator[](int)’:
    build/mq/include/zof/ZuString.hh:45:31: error: ‘self’ was not declared in this scope
     M arc/zmq/index.md
     M zi/src/CMakeLists.txt
     M zi/test/ZiPlatformTest.cc
     M zmq_pgm/PROVENANCE.md
     M zmq_pgm/src/CMakeLists.txt
     M zmq_pgm/src/ZmqPGMCPU.cc
     M zmq_pgm/src/ZmqPGMChecksum.cc
     D zmq_pgm/src/ZmqPGMConfig.hh.in
     M zmq_pgm/src/ZmqPGMEngine.cc
     M zmq_pgm/src/ZmqPGMError.cc
     M zmq_pgm/src/ZmqPGMFramework_.hh
     M zmq_pgm/src/ZmqPGMGSI.cc
     M zmq_pgm/src/ZmqPGMGaloisTables.cc
     M zmq_pgm/src/ZmqPGMGetIfAddrs.cc
     M zmq_pgm/src/ZmqPGMGetIfAddrs_.hh
     D zmq_pgm/src/ZmqPGMGetNetByName.cc
     D zmq_pgm/src/ZmqPGMGetNetByName_.hh
     M zmq_pgm/src/ZmqPGMGetNodeAddr.cc
     M zmq_pgm/src/ZmqPGMGetNodeAddr_.hh
     M zmq_pgm/src/ZmqPGMHistogram.cc
    466547277 [zmq] Archive the phase 004 PGM design transcript
    # OpenPGM provenance
    
    The canonical origin of this C++ fork is [OpenPGM](https://github.com/steve-o/openpgm).
    The repository pins [release 5.3.128](https://github.com/steve-o/openpgm/tree/cd3456a5c437bb542d9af2a37778ec7941dc05a5/openpgm/pgm)
    at `cd3456a5c437bb542d9af2a37778ec7941dc05a5` in `zmq_pgm/ext/openpgm`.
    See the upstream [license notice](LICENSE) and [LGPL text](COPYING).
    
    Paths in the first column are relative to upstream `openpgm/pgm`.
    The second column names files in `zmq_pgm/src` or describes their replacements.
    The source files retain their copyright notices. The Galois table uses
    upstream data with C++ linkage.
    The version translation unit was generated with
    `SOURCE_DATE_EPOCH=1598843649`. The module builds both inputs directly.
    
    The port carries the checksum, header and option initialization changes from
    `ext/openpgm.patch`. The module
    contains the C++ packet, window, repair and platform code. The interoperability
    peer builds separately from canonical OpenPGM.
    
    The packet parse and timer declarations from `include/impl/packet_parse.h`
    and `include/impl/timer.h` moved to their owning types. The old byte-order,
    compiler and integer compatibility headers were replaced by Zu and standard
    C++ declarations. The old list, queue, hash, allocation wrappers for message
    strings, clock and synchronization sources have been replaced by Zm, Zt
    and typed owner records. The table covers the sources still built.
    - [005 · Hub module path](005_hub_module_path/index.md) · 2026-12-22
    - [006 · Hub drain interval](006_drain_interval/index.md) · 2026-12-22
    - [007 · Hub cache-line alignment](007_hub_alignment/index.md) · 2026-12-22
    - [008 · OpenPGM source layout and licensing](008_openpgm_layout/index.md) · 2026-12-22
    - [009 · OpenPGM build configuration](009_pgm_build_config/index.md) · 2026-12-22
    | `mem.c` | `ZmqPGMMem.cc` |
    | `getnetbyname.c` | `ZmqPGMGetNetByName.cc` |
    | `nametoindex.c` | `ZmqPGMNameToIndex.cc` |
    | `include/impl/getnetbyname.h` | `ZmqPGMGetNetByName_.hh` |
    | `include/impl/mem.h` | `ZmqPGMMem_.hh` |
    | `include/impl/nametoindex.h` | `ZmqPGMNameToIndex_.hh` |
    | `include/pgm/mem.h` | `ZmqPGMMem.hh` |
    zi/src/ZiIf.cc:  return name && *name ? if_nametoindex(name) : 0;
        memset (&hints, 0, sizeof(hints));
        hints.ai_family = AF_INET;
        hints.ai_flags = AI_ADDRCONFIG;
        retval = getaddrinfo (hostname, NULL, &hints, &res);
        if (0 != retval) {
            char errbuf[1024];
            setError (error,
    --
                     gaiStrerrorS (errbuf, sizeof (errbuf), retval));
            return false;
        }
    /* NB: getaddrinfo may return multiple addresses, one per interface & family, only the first
     * return result is used.  The sorting order of the list defined by RFC 3484 and /etc/gai.conf
     */
        memcpy (this, &((struct sockaddr_in*)(res->ai_addr))->sin_addr, sizeof(struct in_addr));
        freeaddrinfo (res);
        auto random = ZmLocal(ZmRandom);
        const uint16_t random_val = random->randInt(UINT16_MAX - 1);
        memcpy ((uint8_t*)this + sizeof(struct in_addr), &random_val, sizeof(random_val));
    [20/44] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMMD5.cc.o
    [21/44] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMNet.cc.o
    [22/44] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMPacketBuf.cc.o
    [23/44] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMPacketTest.cc.o
    [24/44] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMPacketParse.cc.o
    ✓ • 0ms

## Activity

    $ x86_64-w64-mingw32-g++ -E -v -x c++ /dev/null 2>&1 | sed -n '/search starts here:/,/End of search/p'; clang++ --version | head -1; rg -n 'Win|mingw' docs/build.md | tail -8; rg 'zi/test/ZiPlatformTest.cc:[0-9]+:[0-9]+: error' /tmp/ziif-test-win.log | head; ls /usr/lib/gcc/x86_64-w64-mingw32/; rg -n 'getIfAddrs\s*\(' zmq_pgm/src/ZmqPGM*.cc | head; rg 'nifQuery\(' zpkt/test -n | head; rg 'CMAKE_HOME_DIRECTORY|Z_COMPONENTS:|Z_TEST_MODULES' build/clang-io-result-asan/CMakeCache.txt
    #include "..." search starts here:
    #include <...> search starts here:
     /usr/lib/gcc/x86_64-w64-mingw32/13-posix/include/c++
     /usr/lib/gcc/x86_64-w64-mingw32/13-posix/include/c++/x86_64-w64-mingw32
     /usr/lib/gcc/x86_64-w64-mingw32/13-posix/include/c++/backward
     /usr/lib/gcc/x86_64-w64-mingw32/13-posix/include
     /usr/lib/gcc/x86_64-w64-mingw32/13-posix/include-fixed
     /usr/lib/gcc/x86_64-w64-mingw32/13-posix/../../../../x86_64-w64-mingw32/include
    End of search list.
    Ubuntu clang version 21.1.8 (6ubuntu1)
    83:JSON-RPC, MCP, gRPC, Protobuf, FlatBuffers, and FIX on Linux and Windows.
    184:- Configure Linux with `zconfig.sh` and Windows with `zconfig.ps1`.
    218:Follow the [Linux or Windows quick start](../README.md#installation) from outside
    227:## Linux-to-Windows CMake configuration
    229:Use a MinGW-w64 cross toolchain file with `CMAKE_SYSTEM_NAME=Windows` and a
    244:  --toolchain /path/to/mingw-toolchain.cmake \
    249:The Windows build can generate and compile the target example without running
    250:its Windows executable. Qualify the target binaries on Windows.
    13-posix
    zmq_pgm/src/ZmqPGMIndexToAddr.cc:73:    if (!getIfAddrs (&ifap, error)) {
    zmq_pgm/src/ZmqPGMIF.cc:224:    if (!getIfAddrs (&ifap, NULL))
    zmq_pgm/src/ZmqPGMIF.cc:582:    if (!getIfAddrs (&ifap, error)) {
    zmq_pgm/src/ZmqPGMGetNodeAddr.cc:31:  if (!getIfAddrs(&list, error)) return false;
    zmq_pgm/src/ZmqPGMGetIfAddrs.cc:28:bool getIfAddrs(ifaddrs **list, Error **error)
    Z_COMPONENTS:STRING=utcp;pkt_afp;pkt_xdp
    Z_TEST_MODULES:STRING=zpkt;zutcp
    CMAKE_HOME_DIRECTORY:INTERNAL=/home/ubuntu/src/z
    ✓ • 0ms

## Activity

    $ inc=/usr/lib/gcc/x86_64-w64-mingw32/13-posix/include/c++; clang++ --target=x86_64-w64-windows-gnu -std=gnu++23 -D_WIN32_WINNT=0x0A00 -DUNICODE -D_UNICODE -isystem "$inc" -isystem "$inc/x86_64-w64-mingw32" -isystem "$inc/backward" -Ibuild/mq/include -I/tmp/z-raw-win-headers.nebMbG -c zi/test/ZiPlatformTest.cc -o /tmp/ZiPlatformTest-win.o > /tmp/ziif-test-clang.log 2>&1; result=$?; head -18 /tmp/ziif-test-clang.log; exit $result
    In file included from zi/test/ZiPlatformTest.cc:9:
    In file included from build/mq/include/zof/ZuTestUtil.hh:25:
    In file included from build/mq/include/zof/ZuTest.hh:40:
    In file included from build/mq/include/zof/ZuSpan.hh:32:
    build/mq/include/zof/ZuArrayFn.hh:212:32: warning: unknown warning group '-Wclass-memaccess', ignored [-Wunknown-warning-option]
      212 | #pragma GCC diagnostic ignored "-Wclass-memaccess"
          |                                ^
    build/mq/include/zof/ZuArrayFn.hh:288:32: warning: unknown warning group '-Wclass-memaccess', ignored [-Wunknown-warning-option]
      288 | #pragma GCC diagnostic ignored "-Wclass-memaccess"
          |                                ^
    In file included from zi/test/ZiPlatformTest.cc:9:
    In file included from build/mq/include/zof/ZuTestUtil.hh:25:
    In file included from build/mq/include/zof/ZuTest.hh:40:
    build/mq/include/zof/ZuSpan.hh:222:32: warning: unknown warning group '-Wnonnull-compare', ignored [-Wunknown-warning-option]
      222 | #pragma GCC diagnostic ignored "-Wnonnull-compare"
          |                                ^
    In file included from zi/test/ZiPlatformTest.cc:12:
    In file included from build/mq/include/zof/ZiPlatform.hh:47:
    ✓ • 1.59s

## Activity

    $ python3 - <<'PY'
        from pathlib import Path
        import re
        p=Path("zi/test/ZiPlatformTest.cc")
        s=p.read_text().replace('#include <zof/ZiPlatform.hh>', '''#include <zof/ZiIf.hh>
        #include <zof/ZiPlatform.hh>
        
        #ifdef _WIN32
        #include <iphlpapi.h>
        #else
        #include <net/if.h>
        #endif''')
        s=s.replace('void testVecInit()', '''static void testInterfaceIndex()
        {
          ZuTestScope(testInterfaceIndex);
        
          ZuCheck(!ZiIf::nameToIndex(nullptr));
          ZuCheck(!ZiIf::nameToIndex(""));
          ZuCheck(!ZiIf::nameToIndex("no/such/interface"));
          char name[IF_NAMESIZE + 1];
        #ifdef _WIN32
          MIB_IF_TABLE2 *table = nullptr;
          ZuCheck(GetIfTable2(&table) == NO_ERROR);
          if (!table) return;
          unsigned index = table->NumEntries ? table->Table[0].InterfaceIndex : 0;
          FreeMibTable(table);
        #else
          unsigned index = ZiIf::nameToIndex("lo");
        #endif
          ZuCheck(index && if_indextoname(index, name) && ZiIf::nameToIndex(name) == index);
        }
        
        void testVecInit()''').replace('  ZuTestCall(testVecInit);','  ZuTestCall(testInterfaceIndex);\n  ZuTestCall(testVecInit);')
        p.write_text(s)
        for f in ['zpktdkfixture','zpktdkpackettest','zpktlooptest']:
         p=Path('zpkt/itest/'+f+'.cc');s=p.read_text().replace('#include <net/if.h>\n','').replace('#include <zof/ZiIf.hh>\n#include "', '#include <zof/ZiIf.hh>\n\n#include "')
         s=s.replace('ZiIf::nameToIndex("zpktp0") == beforeA && ZiIf::nameToIndex("zpktp1") == beforeB,','ZiIf::nameToIndex("zpktp0") == beforeA &&\n\tZiIf::nameToIndex("zpktp1") == beforeB,')
         p.write_text(s)
        p=Path('zmq_pgm/src/ZmqPGMEngine.cc')
        p.write_text(p.read_text().replace(' * - Memory API for debug flags,\n',''))
        p=Path('zmq_pgm/src/ZmqPGMGetNodeAddr.cc')
        s=p.read_text();s=s[:s.index(' * Portable')]+' * Select a local multicast interface address, preferring global scope.\n *\n'+s[s.index(' * Copyright'):]
        s=s.replace('bool found = selected;', 'bool found = selected != nullptr;')
        p.write_text(s)
        p=Path('zmq_pgm/src/ZmqPGMIF.cc')
        s=p.read_text().replace(' *       <nss network name>\n','')
        s=s.replace(' * We could use ZiIf::nameToIndex() but we might as well check that the interface is\n * actually UP and capable of multicast traffic.\n *\n','')
        s=s.replace('/* parse one multicast address, conflict resolution of multiple address families of DNS multicast\n * names is\n * deferred to libc.', '/* Parse a multicast address or resolve a DNS name through Zi.')
        s=s.replace('bool check_ifname = false;', 'unsigned namedIndex = 0;')
        s=s.replace('check_ifname = ZiIf::nameToIndex(ifname) != 0;', 'namedIndex = ZiIf::nameToIndex(ifname);').replace('if (!check_ifname)', 'if (!namedIndex)').replace('if (check_ifname)', 'if (namedIndex)')
        s=s.replace('\t\tconst unsigned ifindex = ZiIf::nameToIndex(ifa->ifa_name);','''\t\tif (namedIndex && strcmp(ifname, ifa->ifa_name)) continue;
        \t\tconst unsigned ifindex = namedIndex ? namedIndex : ZiIf::nameToIndex(ifa->ifa_name);''')
        s=s.replace('''\t\t\tif (0 != strcmp (ifname, ifa->ifa_name))
        \t\t\t\tcontinue;
        
        /* skip devices that fail reverse name lookup */
        \t\t\tif (!has_valid_if_name)
        \t\t\t\tcontinue;
        ''','')
        a=s.index('/* check numeric host */');b=s.index('/* check network address */',a)
        block=s[a:b];i=block.index('\t\t\t\t\tif (!has_valid_if_name)');j=block.index('\t\t\t\t\treturn true;',i)
        s=s[:a]+'''\t\tif (check_addr && !sockaddrCmp(ifa->ifa_addr, reinterpret_cast<sockaddr *>(addr))) {
        '''+re.sub(r'^\t\t','',block[i:j],flags=re.M)+'''\t\t\treturn true;
        \t\t}
        
        '''+s[b:]
        s=s.replace('''\t\tconst unsigned int idx = NULL == ifa->ifa_addr ? 0 :
        \t\t  ZiIf::nameToIndex(ifa->ifa_name);''','''\t\tconst unsigned idx = ZiIf::nameToIndex(ifa->ifa_name);''')
        p.write_text(s)
        PY
        export ZPROVE_JS="$PWD/deps/pnpm/zverify/pnpm-274853ba902d433fd557/node_modules/zprove/bin/zprove.js"; cmake --build build/mq --target zmq_pgm-unit-tests ZiPlatformTest -j6 > /tmp/pgm-memory-build.log 2>&1; status=$?; tail -18 /tmp/pgm-memory-build.log; exit $status
    [27/44] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMReedSolomon.cc.o
    [28/44] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMReceiver.cc.o
    [29/44] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMRx.cc.o
    [30/44] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMSockaddr.cc.o
    [31/44] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMRxWindow.cc.o
    [32/44] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMTSI.cc.o
    [33/44] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMSocket.cc.o
    [34/44] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMSource.cc.o
    [35/44] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMVersion.cc.o
    [36/44] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMWsaError.cc.o
    [37/44] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMTimer.cc.o
    [38/44] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMTxWindow.cc.o
    [39/44] Building CXX object zi/test/CMakeFiles/ZiPlatformTest.dir/ZiPlatformTest.cc.o
    [40/44] Linking CXX executable bin/ZiPlatformTest
    [41/44] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMTx.cc.o
    [42/44] Linking CXX shared module zmq_pgm/src/libZmqPGM.so
    [43/44] Building CXX object zmq_pgm/test/CMakeFiles/ZmqPGMTest.dir/ZmqPGMTest.cc.o
    [44/44] Linking CXX executable bin/ZmqPGMTest
    ✓ • 37.60s

## Activity

    $ ls build/clang-network-audit/compile_commands.json; for t in zpktdkpackettest zpktlooptest zpktmlx_test zpktsf_test; do grep -c "$t.cc" build/clang-network-audit/build.ninja; done; head -16 /tmp/ziif-test-clang.log; tail -5 /tmp/pgm-memory-build.log; cat zmq_pgm/src/ZmqPGMGetIfAddrs_.hh | tail -20; rg -n 'GSI|createFrom' zmq_pgm/src/ZmqPGM.cc; git status --short | tail -14
    build/clang-network-audit/compile_commands.json
    3
    3
    3
    3
    In file included from zi/test/ZiPlatformTest.cc:9:
    In file included from build/mq/include/zof/ZuTestUtil.hh:25:
    In file included from build/mq/include/zof/ZuTest.hh:40:
    In file included from build/mq/include/zof/ZuSpan.hh:32:
    build/mq/include/zof/ZuArrayFn.hh:212:32: warning: unknown warning group '-Wclass-memaccess', ignored [-Wunknown-warning-option]
      212 | #pragma GCC diagnostic ignored "-Wclass-memaccess"
          |                                ^
    build/mq/include/zof/ZuArrayFn.hh:288:32: warning: unknown warning group '-Wclass-memaccess', ignored [-Wunknown-warning-option]
      288 | #pragma GCC diagnostic ignored "-Wclass-memaccess"
          |                                ^
    In file included from zi/test/ZiPlatformTest.cc:9:
    In file included from build/mq/include/zof/ZuTestUtil.hh:25:
    In file included from build/mq/include/zof/ZuTest.hh:40:
    build/mq/include/zof/ZuSpan.hh:222:32: warning: unknown warning group '-Wnonnull-compare', ignored [-Wunknown-warning-option]
      222 | #pragma GCC diagnostic ignored "-Wnonnull-compare"
          |                                ^
    [40/44] Linking CXX executable bin/ZiPlatformTest
    [41/44] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMTx.cc.o
    [42/44] Linking CXX shared module zmq_pgm/src/libZmqPGM.so
    [43/44] Building CXX object zmq_pgm/test/CMakeFiles/ZmqPGMTest.dir/ZmqPGMTest.cc.o
    [44/44] Linking CXX executable bin/ZmqPGMTest
    
    #ifndef ZmqPGMGetIfAddrs__HH
    #define ZmqPGMGetIfAddrs__HH
    
    #if !defined (ZmqPGMFramework_Inside) && !defined (ZmqPGM_COMPILATION)
    #    error "Only <ZmqPGMFramework_.hh> can be included directly."
    #endif
    
    
    #include <ifaddrs.h>
    #include <net/if.h>
    #include "ZmqPGMError.hh"
    
    namespace Zmq::PGMImpl {
    
    bool getIfAddrs(ifaddrs **, Error **);
    
    } // namespace Zmq::PGMImpl
    
    #endif /* ZmqPGMGetIfAddrs__HH */
     M zmq_pgm/src/ZmqPGMTimer.cc
     M zmq_pgm/src/ZmqPGMTxWindow.cc
     M zmq_pgm/src/ZmqPGMVersion.cc
     M zmq_pgm/src/ZmqPGMWsaError.cc
     M zpkt/itest/zpktdkfixture.cc
     M zpkt/itest/zpktdkpackettest.cc
     M zpkt/itest/zpktlooptest.cc
     M zpkt/itest/zpktmlx_test.cc
     M zpkt/itest/zpktsf_test.cc
     M zpkt/src/ZpktIngress.cc
     M zpkt/src/ZpktNif.cc
    ?? arc/zmq/009_pgm_build_config/
    ?? zi/src/ZiIf.cc
    ?? zi/src/ZiIf.hh
    ✓ • 0ms

## Activity

    $ tail -8 /tmp/ziif-test-clang.log; rg 'error:' /tmp/ziif-test-clang.log | head; build/mq/bin/ZiPlatformTest; python3 - <<'PY'
        import json
        for c in json.load(open('build/clang-network-audit/compile_commands.json')):
         if c['file'].endswith('zpktdkfixture.cc'):
          print(c['command'][:1100]);break
        PY
      392 |     if (ptr = static_cast<T *>(o->ptr)) {
          |             ^
          |         (                             )
    build/mq/include/zof/ZmSpecific.hh:392:13: note: use '==' to turn this assignment into an equality comparison
      392 |     if (ptr = static_cast<T *>(o->ptr)) {
          |             ^
          |             ==
    34 warnings generated.
    TAP version 14
    1..4
    # Subtest: testUsernameHostname
        1..2
        ok 1 - !!u
        ok 2 - !!h
    ok 1 - testUsernameHostname
    # Subtest: testInterfaceIndex
        1..4
        ok 1 - !ZiIf::nameToIndex(nullptr)
        ok 2 - !ZiIf::nameToIndex("")
        ok 3 - !ZiIf::nameToIndex("no/such/interface")
        ok 4 - index && if_indextoname(index, name) && ZiIf::nameToIndex(name) == index
    ok 2 - testInterfaceIndex
    # Subtest: testVecInit
        1..2
        ok 1 - v.iov_base == static_cast<ZiVecPtr>(buf)
        ok 2 - static_cast<unsigned>((v).iov_len) == sizeof(buf)
    ok 3 - testVecInit
    # Subtest: testNullPrimitives
        1..2
        ok 1 - Zi::nullHandle(Zi::nullHandle())
        ok 2 - Zi::nullSocket(Zi::nullSocket())
    ok 4 - testNullPrimitives
    /usr/bin/clang++ -DZDEBUG -DZpkt_DPDK_MODULE=\"/home/ubuntu/src/z/build/clang-network-audit/zpkt/dpdk/libZpkt_dpdk.so\" -D_GNU_SOURCE -D_REENTRANT -I/home/ubuntu/src/z/zpkt/itest -I/home/ubuntu/src/z/zpkt/dpdk -I/home/ubuntu/src/z/zpkt/test -I/home/ubuntu/src/z/build/clang-network-audit/include -I/home/ubuntu/src/z/build/clang-network-audit/include/zof -isystem /usr/include/dpdk -isystem /usr/include/dpdk/../x86_64-linux-gnu/dpdk -isystem /usr/include/dbus-1.0 -isystem /usr/lib/x86_64-linux-gnu/dbus-1.0/include -g -std=gnu++23 -fvisibility=hidden -Wall -Wno-parentheses -Wno-sign-compare -Wno-unused-function -Wno-empty-body -Wno-misleading-indentation -fno-math-errno -fno-trapping-math -fno-rounding-math -Wno-invalid-offsetof -fconstexpr-steps=10000000 -Wno-unused-private-field -Wno-deprecated-enum-enum-conversion -Wno-deprecated-enum-compare -Wno-deprecated-anon-enum-enum-conversion -Wno-defaulted-function-deleted -Wno-unknown-warning-option -Wno-ignored-optimization-argument -Wno-int-in-bool-context -Wno-varargs -Wno-unneeded-internal-declaration -ftemplate-backtrace-limit=0 -march=
    ✓ • 0ms

## Activity

    $ ZMQ_NETWORK='enp39s0;239.192.42.1' ctest --test-dir build/mq -R '^zmq_pgm-unit$' --output-on-failure && ctest --test-dir build/mq -R '^zmq_pgm-unit$' --output-on-failure
    Test project /home/ubuntu/src/z/build/mq
        Start 2: zmq_pgm-unit
    1/1 Test #2: zmq_pgm-unit .....................   Passed    0.13 sec
    
    100% tests passed, 0 tests failed out of 1
    
    Label Time Summary:
    zmq_pgm-unit    =   0.13 sec*proc (1 test)
    
    Total Test time (real) =   0.13 sec
    Test project /home/ubuntu/src/z/build/mq
        Start 2: zmq_pgm-unit
    1/1 Test #2: zmq_pgm-unit .....................   Passed    0.13 sec
    
    100% tests passed, 0 tests failed out of 1
    
    Label Time Summary:
    zmq_pgm-unit    =   0.13 sec*proc (1 test)
    
    Total Test time (real) =   0.13 sec
    ✓ • 119ms

## Activity

    $ python3 - <<'PY'
        import shlex,subprocess,json,pathlib,concurrent.futures
        cmds={}
        for c in json.load(open('build/clang-network-audit/compile_commands.json')):
         f=pathlib.Path(c['file'])
         if f.name not in ['zpktdkfixture.cc','zpktdkpackettest.cc','zpktlooptest.cc','zpktmlx_test.cc','zpktsf_test.cc']:continue
         a=shlex.split(c['command'])
         i=a.index('-o');del a[i:i+2]
         a.remove('-c');a+=['-fsyntax-only','-I'+str(pathlib.Path('build/mq/include').resolve())]
         cmds[f.name]=(a,c['directory'])
        def run(f):
         a,d=cmds[f];r=subprocess.run(a,cwd=d,capture_output=True,text=True)
         print(f,r.returncode,r.stderr[:500],flush=True)
         return r.returncode
        with concurrent.futures.ThreadPoolExecutor(4) as pool:exit(max(pool.map(run,cmds)))
        PY
    zpktlooptest.cc 0
    zpktsf_test.cc 0
    zpktdkfixture.cc 0
    zpktdkpackettest.cc 0
    zpktmlx_test.cc 0
    ✓ • 6.11s

## Activity

    $ git diff --check; git diff -- zi/src/CMakeLists.txt zpkt/src/ZpktNif.cc zpkt/src/ZpktIngress.cc zmq_pgm/src/ZmqPGMReedSolomon.cc | head -110; rg 'if_nametoindex|memAlloc|mallocN|ZmqPGMMem|memGcFriendly|GetNetByName|dupenvS|\b(malloc|calloc|realloc|free)\s*\(' zmq_pgm/src zpkt/src zpkt/itest zi/src/ZiIf.cc | head -20; ls arc/zmq; ls -l /tmp/ZiPlatformTest-win.o; head -14 zi/src/ZiIf.hh; git diff -- zmq_pgm/src/ZmqPGMEngine.cc | tail -47
    diff --git a/zi/src/CMakeLists.txt b/zi/src/CMakeLists.txt
    index f678a4842..06ca096c9 100644
    --- a/zi/src/CMakeLists.txt
    +++ b/zi/src/CMakeLists.txt
    @@ -1,5 +1,5 @@
     if(WIN32)
    -  set(z_io_libs ws2_32 wsock32 dnsapi advapi32)
    +  set(z_io_libs ws2_32 wsock32 iphlpapi dnsapi advapi32)
     else()
       set(z_io_libs ${CMAKE_DL_LIBS})
     endif()
    @@ -16,6 +16,7 @@ z_add_library(Zi
         ZiFile.cc
         ZiGlob.cc
         ZiIOContext.hh
    +    ZiIf.cc
         ZiIP.cc
         ZiMxParams.cc
         ZiThreadParams.cc
    @@ -39,6 +40,7 @@ z_add_library(Zi
         ZiDir.hh
         ZiFile.hh
         ZiGlob.hh
    +    ZiIf.hh
         ZiIP.hh
         ZiModule.hh
         ZiMultiplex.hh
    diff --git a/zmq_pgm/src/ZmqPGMReedSolomon.cc b/zmq_pgm/src/ZmqPGMReedSolomon.cc
    index d36f308e8..5ffcf3c45 100644
    --- a/zmq_pgm/src/ZmqPGMReedSolomon.cc
    +++ b/zmq_pgm/src/ZmqPGMReedSolomon.cc
    @@ -24,9 +24,6 @@
      * Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
      */
    
    -#ifdef ZmqPGM_HAVE_CONFIG
    -#    include <ZmqPGMConfig.hh>
    -#endif
     #include "ZmqPGMFramework_.hh"
    
     #ifdef USE_GALOIS_SSE3
    @@ -417,13 +414,10 @@ ReedSolomon::create(
      *
      * Be careful, Harry!
      */
    -#ifdef USE_MALLOC_MATRIX
    -    GF8* V = ZmqPGM_NEW0 (GF8, n * k);
    -#else
         auto VStorage = ZmScratch(GF8, unsigned(n) * k);
         GF8* V = VStorage.data();
         memset (V, 0, n * k);
    -#endif
    +
         GF8* p = V + k;
         V[0] = 1;
         for (uint_fast8_t j = 0; j < (n - 1); j++)
    @@ -456,10 +450,6 @@ ReedSolomon::create(
      */
         matmul (V_kn, V_kk, GM.data() + (k * k), n - k, k, k);
    
    -#ifdef USE_MALLOC_MATRIX
    -    memFree (V);
    -#endif
    -
     /* 4: set identity matrix for original data
      */
         for (uint_fast8_t i = 0; i < k; i++)
    diff --git a/zpkt/src/ZpktIngress.cc b/zpkt/src/ZpktIngress.cc
    index 0895b3eb2..a7d792ff7 100644
    --- a/zpkt/src/ZpktIngress.cc
    +++ b/zpkt/src/ZpktIngress.cc
    @@ -19,6 +19,7 @@
     #include <zof/ZuID.hh>
    
     #include <zof/ZmAssert.hh>
    +#include <zof/ZiIf.hh>
     #include <zof/ZpktNif.hh>
    
     namespace Zpkt {
    @@ -111,7 +112,7 @@ static int install(int fd, unsigned ifindex, const char *device)
         return EPROTO;
       if (reply.ack.error) return -reply.ack.error;
       if (reply.header.nlmsg_seq != 3) return EPROTO;
    -  return if_nametoindex(device) == ifindex ? 0 : ENODEV;
    +  return ZiIf::nameToIndex(device) == ifindex ? 0 : ENODEV;
     }
    
     int nifClaimIngress(unsigned ifindex)
    diff --git a/zpkt/src/ZpktNif.cc b/zpkt/src/ZpktNif.cc
    index 5a039da72..565f26c21 100644
    --- a/zpkt/src/ZpktNif.cc
    +++ b/zpkt/src/ZpktNif.cc
    @@ -13,6 +13,7 @@
     #include <linux/if_arp.h>
    
     #include <zof/ZuString.hh>
    +#include <zof/ZiIf.hh>
     #include <zof/ZpktNif.hh>
    
     namespace Zpkt {
    @@ -178,7 +179,7 @@ ZuUnion<NifInfo, ZeException> nifQuery(ZuCSpan name)
       char text[IF_NAMESIZE];
       memcpy(text, name.data(), name.length());
       text[name.length()] = 0;
    -  auto index = if_nametoindex(text);
    +  auto index = ZiIf::nameToIndex(text);
       if (!index) {
         auto error = ZeLastError;
         return ZeEXCEPT(Error, "Zpkt", ([name = ZeString{name}, error](auto &out) {
    zi/src/ZiIf.cc:  return name && *name ? if_nametoindex(name) : 0;
    zpkt/itest/zpktsf_test.cc:      ingress->free(data);
    zpkt/itest/zpktsf_test.cc:    else ingress->free(data);
    zpkt/itest/zpktsf_test.cc:    ingress->free(data);
    zpkt/itest/zpktsf_test.cc:    ingress->free(held[i]);
    zpkt/itest/zpktsf_test.cc:    for (auto data : held) if (data) ingress->free(data);
    zpkt/itest/zpktsf_test.cc:    if (packet) tx->free(packet);
    zpkt/itest/zpktsf_test.cc:      if (a) tx->free(a);
    zpkt/itest/zpktsf_test.cc:      if (b) tx->free(b);
    zpkt/itest/zpktsf_test.cc:    tx->free(a);
    zpkt/itest/zpktsf_test.cc:    tx->free(b);
    zpkt/itest/zpktsf_test.cc:    for (unsigned i = 0; i < allocated; ++i) tx->free(packets[i]);
    zpkt/itest/zpktsf_test.cc:    fixture.tx->free(intact);
    zpkt/itest/zpktsf_test.cc:  fixture.tx->free(packet);
    zpkt/itest/zpktmlx_test.cc:      ingress->free(data);
    zpkt/itest/zpktmlx_test.cc:    else ingress->free(data);
    zpkt/itest/zpktmlx_test.cc:    ingress->free(data);
    zpkt/itest/zpktmlx_test.cc:      ingress->free(held[0]);
    zpkt/itest/zpktmlx_test.cc:    for (auto data : held) if (data) ingress->free(data);
    zpkt/itest/zpktmlx_test.cc:    if (packet) tx->free(packet);
    000_amqp_protocol
    001_kafka
    002_data_model
    003_initial_pgm
    004_zmq_pgm
    005_hub_module_path
    006_drain_interval
    007_hub_alignment
    008_openpgm_layout
    009_pgm_build_config
    index.md
    -rw-rw-r-- 1 ubuntu ubuntu 264252 Dec 22 12:40 /tmp/ZiPlatformTest-win.o
    //  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
    //  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2
    
    // (c) Copyright 2026 Huw Rogers
    // This code is licensed by the MIT license (see LICENSE for details)
    
    // Network interface lookup
    
    #ifndef ZiIf_HH
    #define ZiIf_HH
    
    #ifndef ZiLib_HH
    #include <zof/ZiLib.hh>
    #endif
      * - Thread API to detect #cores,
      * - Logging API for global lock and debug flags,
    - * - Memory API for debug flags,
      * - PRNG API for global lock on global generator,
      * - Timing API for calibration, device locking as appropriate,
      * - PGM protocol# resolution,
    @@ -27,13 +26,8 @@
      * Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
      */
    
    -#ifdef ZmqPGM_HAVE_CONFIG
    -#    include <ZmqPGMConfig.hh>
    -#endif
    -
     #include "ZmqPGMI18n_.hh"
     #include "ZmqPGMFramework_.hh"
    -#include "ZmqPGMMem_.hh"
     #include "ZmqPGMEngine.hh"
     #include "ZmqPGMVersion.hh"
    
    @@ -66,8 +60,6 @@ init (
                   "", buildRevision ? ")" : "",
                 buildDate, buildTime, buildSystem, buildMachine);
    
    -    memInit();
    -
    
     #ifdef _WIN32
         WORD wVersionRequested = MAKEWORD (2, 2);
    @@ -105,8 +97,6 @@ init (
     #ifdef _WIN32
     err_shutdown:
    
    -    memShutdown();
    -
         --refCount;
         return false;
     #endif
    @@ -130,8 +120,6 @@ shutdown (void)
         WSACleanup();
     #endif
    
    -    memShutdown();
    -
         return true;
     }
    
    ✓ • 0ms

## Activity

    $ python3 - <<'PY'
        from pathlib import Path
        import re
        p=Path('zmq_pgm/PROVENANCE.md')
        s=p.read_text()
        s=re.sub(r'^\| .*?\| `ZmqPGM(?:Mem|GetNetByName|NameToIndex)_?\.(?:cc|hh)` \|\n','',s,flags=re.M)
        s=s.replace('C++ declarations. The old list, queue, hash, allocation wrappers for message\nstrings, clock and synchronization sources have been replaced by Zm, Zt\nand typed owner records. The table covers the sources still built.', '''C++ declarations. Zm, Zt and typed owner records replace the upstream
        containers, clock and synchronization code.
        
        The port uses the Linux interface list directly and releases it with
        `freeifaddrs`. This removes the private address copies and the remaining
        OpenPGM allocation wrappers. `ZiIf::nameToIndex` handles device names.
        `ZiIP` and `ZiSockAddr` replace the network alias database for group and
        host lookup. The table covers the sources still built.''')
        p.write_text(s)
        p=Path('zmq_pgm/README.md')
        s=p.read_text().replace('Use an interface and multicast group reachable by all participants.', '''Use an interface and multicast group reachable by all participants.
        Specify a device name or local address before the semicolon. An empty
        interface selects an active multicast-capable interface of the requested
        family, preferring a non-link-local address. Specify the interface explicitly
        on hosts with multiple eligible devices. Hostnames use the first address
        returned by Zi. Use a multicast address or DNS name for the group.
        The module no longer reads `PGM_NETDB` or the system network alias database.''')
        p.write_text(s)
        p=Path('arc/zmq/010_pgm_interface_lookup');p.mkdir(exist_ok=True)
        (p/'index.md').write_text('''# 010 · PGM memory and interface lookup
        
        Removed the OpenPGM memory wrappers and `PGM_DEBUG=gc-friendly` handling.
        The [Linux interface list](../../../zmq_pgm/src/ZmqPGMGetIfAddrs.cc) stays
        with libc until `freeifaddrs`. Default address selection reads that list
        directly. Reed–Solomon matrix scratch uses `ZmScratch`.
        
        [ZiIf](../../../zi/src/ZiIf.hh) exposes native interface name lookup for
        Linux and Windows. Zpkt and the PGM backend use it. The
        [PGM configuration guide](../../../zmq_pgm/README.md#configuration)
        describes interface selection and the move from network aliases to Zi
        host resolution.
        
        Linux builds of Zi, Zpkt and ZmqPGM passed. ZiPlatformTest passed and the
        six PGM unit cases passed with both default and named interfaces. The five
        changed Zpkt interoperability sources passed syntax checks. Cross-compiled
        ZiIf and linked it against MinGW IP Helper. Clang also cross-compiled
        ZiPlatformTest. Native Windows execution and hardware interoperability
        remain unverified.
        ''')
        p=Path('arc/zmq/index.md')
        with p.open('a') as f:f.write('- [010 · PGM memory and interface lookup](010_pgm_interface_lookup/index.md) · 2026-12-22\n')
        PY
        git diff --check; git status --short | tail -13; rg 'ZmqPGMMem|ZmqPGMNameToIndex|ZmqPGMGetNetByName|memAlloc|memGcFriendly|mallocN|dupenvS|memResize|memdup|ZmqPGM_NEW' zmq_pgm -g '!**/ext/**' || true; git diff --stat -- zmq_pgm/PROVENANCE.md; rg 'ZiIf|ZiIP' zmq_pgm/src/ZmqPGMIF.cc
     M zmq_pgm/src/ZmqPGMVersion.cc
     M zmq_pgm/src/ZmqPGMWsaError.cc
     M zpkt/itest/zpktdkfixture.cc
     M zpkt/itest/zpktdkpackettest.cc
     M zpkt/itest/zpktlooptest.cc
     M zpkt/itest/zpktmlx_test.cc
     M zpkt/itest/zpktsf_test.cc
     M zpkt/src/ZpktIngress.cc
     M zpkt/src/ZpktNif.cc
    ?? arc/zmq/009_pgm_build_config/
    ?? arc/zmq/010_pgm_interface_lookup/
    ?? zi/src/ZiIf.cc
    ?? zi/src/ZiIf.hh
     zmq_pgm/PROVENANCE.md | 22 ++++++++++------------
     1 file changed, 10 insertions(+), 12 deletions(-)
    #include <zof/ZiIf.hh>
    #include <zof/ZiIP.hh>
            const unsigned idx = ZiIf::nameToIndex(ifa->ifa_name);
        namedIndex = ZiIf::nameToIndex(ifname);
          ZiIP ip;
            const unsigned ifindex = namedIndex ? namedIndex : ZiIf::nameToIndex(ifa->ifa_name);
      ZiIP ip;
        ZiIP::parse(ip, ZuCSpan{text.data() + 1, text.length() - 2});
    ✓ • 0ms

## Assistant

Added `ZiIf::nameToIndex()` for Linux and Windows, and migrated `zpkt` and `zmq_pgm` to use it.

Removed OpenPGM’s allocation wrappers and private network-name lookup. PGM now uses native interface enumeration and Zi address resolution. This drops `PGM_NETDB` and `/etc/networks` alias support.

**Verification passed**
- Linux builds of Zi, Zpkt and ZmqPGM
- ZiPlatformTest and all six PGM tests with default and named interfaces
- Windows cross-compilation and IP Helper linkage

Native Windows execution and hardware interoperability remain unverified.

## User

why does `ZmqPGMIndexTo*.{hh,cc}` still exist?

## Assistant

I’ll trace both helpers and check which callers still need them.

## Activity

    $ rg -n 'ifIndexto(name|addr)|ZmqPGMIndexTo(Name|Addr)|if_indextoname' zmq_pgm/src; cat zmq_pgm/src/ZmqPGMIndexToName.cc | tail -55; tail -76 zmq_pgm/src/ZmqPGMIndexToAddr.cc; sed -n '330,382p' zmq_pgm/src/ZmqPGMSocket.cc; rg -n 'ir_address|ir_interface|bind\(' zmq_pgm/src/ZmqPGM.cc; cat zi/src/ZiIf.hh; rg -n 'ifIndextoname|ifIndextoaddr' zmq_pgm -g'!**/ext/**'
    zmq_pgm/src/ZmqPGMIndexToAddr.cc:43:ifIndextoaddr (
    zmq_pgm/src/ZmqPGMFramework_.hh:55:#include "ZmqPGMIndexToAddr_.hh"
    zmq_pgm/src/ZmqPGMFramework_.hh:56:#include "ZmqPGMIndexToName_.hh"
    zmq_pgm/src/ZmqPGMIndexToName.cc:35:ifIndextoname (
    zmq_pgm/src/ZmqPGMIndexToName.cc:41:/* Vista+ implements if_indextoname for IPv6 */
    zmq_pgm/src/ZmqPGMIndexToName.cc:42:    return if_indextoname (ifindex, ifname);
    zmq_pgm/src/ZmqPGMIndexToName_.hh:22:#ifndef ZmqPGMIndexToName__HH
    zmq_pgm/src/ZmqPGMIndexToName_.hh:23:#define ZmqPGMIndexToName__HH
    zmq_pgm/src/ZmqPGMIndexToName_.hh:34: char* ifIndextoname (unsigned, char*);
    zmq_pgm/src/ZmqPGMIndexToName_.hh:38:#endif /* ZmqPGMIndexToName__HH */
    zmq_pgm/src/ZmqPGMSocket.cc:357:    else if (!ifIndextoaddr(send_req->ir_interface, family, send_req->ir_scope_id,
    zmq_pgm/src/ZmqPGMIndexToAddr_.hh:22:#ifndef ZmqPGMIndexToAddr__HH
    zmq_pgm/src/ZmqPGMIndexToAddr_.hh:23:#define ZmqPGMIndexToAddr__HH
    zmq_pgm/src/ZmqPGMIndexToAddr_.hh:38: bool ifIndextoaddr (const unsigned, const sa_family_t, const uint32_t,
    zmq_pgm/src/ZmqPGMIndexToAddr_.hh:43:#endif /* ZmqPGMIndexToAddr__HH */
    zmq_pgm/src/CMakeLists.txt:13:  ZmqPGMIndexToAddr.cc
    zmq_pgm/src/CMakeLists.txt:14:  ZmqPGMIndexToName.cc
     * Copyright (c) 2006-2011 Miru Limited.
     *
     * This library is free software; you can redistribute it and/or
     * modify it under the terms of the GNU Lesser General Public
     * License as published by the Free Software Foundation; either
     * version 2.1 of the License, or (at your option) any later version.
     *
     * This library is distributed in the hope that it will be useful,
     * but WITHOUT ANY WARRANTY; without even the implied warranty of
     * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
     * Lesser General Public License for more details.
     *
     * You should have received a copy of the GNU Lesser General Public
     * License along with this library; if not, write to the Free Software
     * Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
     */
    
    #ifdef _WIN32
    #    include <ws2tcpip.h>
    #    include <iphlpapi.h>
    #endif
    #include "ZmqPGMFramework_.hh"
    
    namespace Zmq::PGMImpl {
    
    //#define INDEXTONAME_DEBUG
    
    char*
    ifIndextoname (
        unsigned int        ifindex,
        char*            ifname
        )
    {
    #if !defined( _WIN32 )
    /* Vista+ implements if_indextoname for IPv6 */
        return if_indextoname (ifindex, ifname);
    #else
    /* Windows maintains a few different numbers for each interface, the
     * number returned by GetIfEntry has shown to be the same as that
     * determined by GetAdaptersAddresses and GetAdaptersInfo.
     */
        if (!(NULL != ifname)) return NULL;
    
        MIB_IFROW ifRow = { .dwIndex = ifindex };
        const DWORD dwRetval = GetIfEntry (&ifRow);
        if (NO_ERROR != dwRetval)
            return NULL;
        strcpy (ifname, (char*)ifRow.wszName);
        return ifname;
    #endif /* _WIN32 */
    }
    
    /* eof */
    
    } // namespace Zmq::PGMImpl
    
    //#define INDEXTOADDR_DEBUG
    
    
    /* interfaces indexes refer to the link layer, we want to find the internet layer address.
     * the big problem is that multiple IPv6 addresses can be bound to one link - called scopes.
     * we can just pick the first scope and let IP routing handle the rest.
     */
    
    bool
    ifIndextoaddr (
        const unsigned          ifindex,
        const sa_family_t      iffamily,
        const uint32_t          ifscope,
        struct sockaddr* __restrict__ ifsa,
        Error**     __restrict__ error
        )
    {
        if (!(NULL != ifsa)) return false;
    
        if (0 == ifindex)        /* any interface or address */
        {
            ifsa->sa_family = iffamily;
            switch (iffamily) {
            case AF_INET:
                ((struct sockaddr_in*)ifsa)->sin_addr.s_addr = INADDR_ANY;
                break;
    
            case AF_INET6:
                ((struct sockaddr_in6*)ifsa)->sin6_addr = in6addr_any;
                break;
    
            default:
                return false;
                break;
            }
            return true;
        }
    
        struct ifaddrs *ifap, *ifa;
        if (!getIfAddrs (&ifap, error)) {
            prefixError (error,
                     ZmqPGM_TR("Enumerating network interfaces: "));
            return false;
        }
    
        for (ifa = ifap; ifa; ifa = ifa->ifa_next)
        {
            if (NULL == ifa->ifa_addr ||
                ifa->ifa_addr->sa_family != iffamily)
                continue;
    
            const unsigned i = ZiIf::nameToIndex(ifa->ifa_name);
            ZmAssert(0 != i);
            if (i == ifindex)
            {
                if (ifscope && ifscope != sockaddrScopeId (ifa->ifa_addr))
                    continue;
                memcpy (ifsa, ifa->ifa_addr, sockaddrLen(ifa->ifa_addr));
                freeifaddrs (ifap);
                return true;
            }
        }
    
        setError (error,
                 ZmqPGM_ERROR_DOMAIN_IF,
                 ZmqPGM_ERROR_NODEV,
                 ZmqPGM_TR("No matching network interface index: %i"),
                 ifindex);
        freeifaddrs (ifap);
        return false;
    }
    
    /* eof */
    
    } // namespace Zmq::PGMImpl
                        TxWindow::create(&tsi,
                                0,            /* MAX_TPDU */
                                txw_sqns,        /* TXW_SQNS */
                                0,            /* TXW_SECS */
                                0,            /* TXW_MAX_RTE */
                                use_ondemand_parity ||
                                  use_proactive_parity,
                                rs_n,
                                rs_k) :
                        TxWindow::create(&tsi,
                                max_tpdu,        /* MAX_TPDU */
                                0,            /* TXW_SQNS */
                                txw_secs,        /* TXW_SECS */
                                txw_max_rte,    /* TXW_MAX_RTE */
                                use_ondemand_parity ||
                                  use_proactive_parity,
                                rs_n,
                                rs_k);
            ZmAssert(NULL != window);
        }
    
    /* create peer list */
        if (can_recv_data) peerIndex = new PeerIndex{};
    
    /* The source address is carried in SPMs. Binding and membership belong to Zi. */
        if (send_req->ir_address.ss_family == family)
            send_addr = send_req->ir_address;
        else if (!ifIndextoaddr(send_req->ir_interface, family, send_req->ir_scope_id,
                reinterpret_cast<struct sockaddr*>(&send_addr), error)) {
            lock.unlock();
            return false;
        }
        auto addr = reinterpret_cast<struct sockaddr*>(&send_addr);
        bool wildcard = family == AF_INET ?
            !reinterpret_cast<sockaddr_in*>(addr)->sin_addr.s_addr :
            !memcmp(&reinterpret_cast<sockaddr_in6*>(addr)->sin6_addr, &in6addr_any,
                sizeof(in6addr_any));
        if (wildcard && !getMulticastEnabledNodeAddr(family, addr, sizeof(send_addr), error)) {
            lock.unlock();
            return false;
        }
    
    /* rx to nak processor notify channel */
        if (can_send_data)
        {
    /* setup rate control */
            if (txw_max_rte > 0) {
                ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_RATE_CONTROL,
                  ZmqPGM_TR("Setting rate regulation to %zd bytes per second."),
                        txw_max_rte);
                rate_control.create(txw_max_rte, iphdr_len, max_tpdu);
                is_controlled_spm   = true;    /* must always be set */
            } else
    115:  iface.ir_interface = group.gsr_interface;
    116:  iface.ir_address = group.gsr_addr;
    //  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
    //  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2
    
    // (c) Copyright 2026 Huw Rogers
    // This code is licensed by the MIT license (see LICENSE for details)
    
    // Network interface lookup
    
    #ifndef ZiIf_HH
    #define ZiIf_HH
    
    #ifndef ZiLib_HH
    #include <zof/ZiLib.hh>
    #endif
    
    namespace ZiIf {
      // Native interface name (the NetIO name on Windows). Zero means failure.
      ZiAPI unsigned nameToIndex(const char *name);
    }
    
    #endif /* ZiIf_HH */
    zmq_pgm/src/ZmqPGMIndexToAddr.cc:43:ifIndextoaddr (
    zmq_pgm/src/ZmqPGMIndexToName.cc:35:ifIndextoname (
    zmq_pgm/src/ZmqPGMIndexToName_.hh:34: char* ifIndextoname (unsigned, char*);
    zmq_pgm/src/ZmqPGMSocket.cc:357:    else if (!ifIndextoaddr(send_req->ir_interface, family, send_req->ir_scope_id,
    zmq_pgm/src/ZmqPGMIndexToAddr_.hh:38: bool ifIndextoaddr (const unsigned, const sa_family_t, const uint32_t,
    ✓ • 0ms

## User

delete them

## Assistant

I’ll delete both helpers and check how the parser supplies the source address, so an explicit interface can’t silently fall back to another device.

## Activity

    $ rg -n 'gsr_addr|gsr_interface|ir_addr|ir_interface|resolve_interface|gsr_group' zmq_pgm/src/ZmqPGMIF.cc | tail -64; rg -n 'InterfaceReq|ir_scope_id|send_req|recv_req|bind3|bindSocket' zmq_pgm/src; sed -n '108,126p' zmq_pgm/src/ZmqPGM.cc; rg -n 'IndexTo|indexto' zmq_pgm/PROVENANCE.md; tail -4 arc/zmq/index.md; git status --short | head -15
    59:    unsigned int        ir_interface;        /* interface index */
    60:    struct sockaddr_storage    ir_addr;        /* interface address */
    68:    sizeof("ir_name: \"\", ir_flags: \"\", ir_interface: , ir_addr: \"\"") - 1 +
    154:    if (0 != sockaddrNtop ((struct sockaddr*)&ir->ir_addr, addr, sizeof (addr)))
    157:      "if_name: \"%s\", ir_flags: \"%s\", ir_interface: %d, ir_addr: \"%s\"",
    160:        ir->ir_interface,
    173:    if (0 != sockaddrNtop ((const struct sockaddr*)&gsr->gsr_group, group, sizeof (group)))
    177:    if (0 != sockaddrNtop ((const struct sockaddr*)&gsr->gsr_addr, addr, sizeof (addr)))
    180:      "gsr_interface = %u, gsr_group = \"%s\", gsr_source = \"%s\", gsr_addr = \"%s\"",
    181:        gsr->gsr_interface, group, source, addr);
    279:        struct sockaddr* addr = (struct sockaddr*)&res->recvGroups[0].gsr_group;
    638:            ir->ir_interface = ifindex;
    639:            memcpy (&ir->ir_addr, ifa->ifa_addr,
    709:                ir->ir_interface = ifindex;
    710:                memcpy (&ir->ir_addr, ifa->ifa_addr, sockaddrLen (ifa->ifa_addr));
    769:                ir->ir_interface = ifindex;
    770:                memcpy (&ir->ir_addr, ifa->ifa_addr, sockaddrLen (ifa->ifa_addr));
    785:            ir->ir_interface = ifindex;
    788:                memcpy (&ir->ir_addr, ifa->ifa_addr, sockaddrLen (ifa->ifa_addr));
    791:                memset (&ir->ir_addr, 0, sizeof (struct sockaddr_storage));
    918:        ir.ir_addr.ss_family = family;
    933:            ir.ir_addr.ss_family = AF_UNSPEC;
    1012:        auto address = reinterpret_cast<sockaddr*>(&group.gsr_group);
    1014:        memcpy(&group.gsr_source, &group.gsr_group, sockaddrLen(address));
    1024:        group.gsr_interface = ir.ir_interface;
    1025:        memcpy(&group.gsr_addr, &ir.ir_addr,
    1026:            sockaddrLen(reinterpret_cast<const sockaddr*>(&ir.ir_addr)));
    1052:    if (AF_UNSPEC == ir->ir_addr.ss_family)
    1058:        *address_family = ir->ir_addr.ss_family;
    1082:            ZmqPGM_LOG_DEBUG ("resolve_interface() failed: %s",
    1101:resolve_interface (
    1118:                ZmqPGM_LOG_DEBUG ("resolve_interface() failed: %s",
    1130:            ir->ir_interface = sockaddrScopeId ((struct sockaddr*)&addr);
    1131:            memcpy (&ir->ir_addr, &addr, sockaddrLen ((struct sockaddr*)&addr));
    1150:                ZmqPGM_LOG_DEBUG ("resolve_interface() failed: %s",
    1158:                  sockaddr*)&resolved_interface.ir_addr, s, sizeof(s)))
    1163:            ir->ir_interface = resolved_interface.ir_interface;
    1164:            memcpy (&ir->ir_addr, &resolved_interface.ir_addr,
    1165:              sockaddrLen ((struct sockaddr*)&resolved_interface.ir_addr));
    1256:    if (AF_UNSPEC == interface_list[0].ir_addr.ss_family) {
    1257:        if (!resolve_interface (family, &interface_list[0], error)) {
    1272:        gsr->gsr_interface = interface_list[0].ir_interface;
    1273:        if (!set_default_multicast_group (family, (struct sockaddr*)&gsr->gsr_group)) {
    1282:            if (0 != sockaddrNtop ((struct sockaddr*)&gsr->gsr_group, s, sizeof (s)))
    1288:        memcpy (&gsr->gsr_source, &gsr->gsr_group, sockaddrLen ((struct
    1289:          sockaddr*)&gsr->gsr_group));
    1344:    send_gsr->gsr_interface = primary_interface->ir_interface;
    1345:    memcpy (&send_gsr->gsr_addr, &primary_interface->ir_addr,
    1346:      sockaddrLen ((const struct sockaddr*)&primary_interface->ir_addr));
    1347:    if (!parse_group (family, entity, (struct sockaddr*)&send_gsr->gsr_group, error))
    1360:    if (AF_UNSPEC == primary_interface->ir_addr.ss_family)
    1365:            if (!parse_interface (send_gsr->gsr_group.ss_family,
    1383:            send_gsr->gsr_interface = ir.ir_interface;
    1384:            ((struct sockaddr_in6*)&send_gsr->gsr_group)->sin6_scope_id =
    1385:              sockaddrScopeId ((struct sockaddr*)&ir.ir_addr);
    1386:            memcpy (&send_gsr->gsr_addr, &ir.ir_addr,
    1387:              sockaddrLen ((struct sockaddr*)&ir.ir_addr));
    1392:    memcpy (&send_gsr->gsr_source, &send_gsr->gsr_group, sockaddrLen ((struct
    1393:      sockaddr*)&send_gsr->gsr_group));
    1397:    if (AF_INET6 == send_gsr->gsr_group.ss_family) {
    1398:        ((struct sockaddr_in6*)&send_gsr->gsr_group)->sin6_scope_id = 0;
    1601: * gsr_source is copied from gsr_group for ASM, caller needs to populate gsr_source for SSM.
    zmq_pgm/src/ZmqPGMSocket.hh:70:struct InterfaceReq {
    zmq_pgm/src/ZmqPGMSocket.hh:72:    uint32_t                ir_scope_id;
    zmq_pgm/src/ZmqPGM.cc:115:  PGMImpl::InterfaceReq iface{};
    zmq_pgm/src/ZmqPGMSocket.cc:141:    const struct InterfaceReq*const send_req,
    zmq_pgm/src/ZmqPGMSocket.cc:143:    const socklen_t                   send_req_len,
    zmq_pgm/src/ZmqPGMSocket.cc:144:    const struct InterfaceReq*const recv_req,
    zmq_pgm/src/ZmqPGMSocket.cc:145:    const socklen_t                   recv_req_len,
    zmq_pgm/src/ZmqPGMSocket.cc:152:    if (!(NULL != send_req)) return false;
    zmq_pgm/src/ZmqPGMSocket.cc:153:    if (!(sizeof(struct InterfaceReq) == send_req_len)) return false;
    zmq_pgm/src/ZmqPGMSocket.cc:154:    if (!(NULL != recv_req)) return false;
    zmq_pgm/src/ZmqPGMSocket.cc:155:    if (!(sizeof(struct InterfaceReq) == recv_req_len)) return false;
    zmq_pgm/src/ZmqPGMSocket.cc:285:      ("bind3 (sock:%p sockaddr:%p sockaddrlen:%u send-req:%p send-req-len:%u recv-req:%p "
    zmq_pgm/src/ZmqPGMSocket.cc:288:           (const void*)send_req, (unsigned)send_req_len, (const void*)recv_req,
    zmq_pgm/src/ZmqPGMSocket.cc:289:           (unsigned)recv_req_len, (const void*)error);
    zmq_pgm/src/ZmqPGMSocket.cc:355:    if (send_req->ir_address.ss_family == family)
    zmq_pgm/src/ZmqPGMSocket.cc:356:        send_addr = send_req->ir_address;
    zmq_pgm/src/ZmqPGMSocket.cc:357:    else if (!ifIndextoaddr(send_req->ir_interface, family, send_req->ir_scope_id,
    zmq_pgm/src/ZmqPGMSocket_.hh:205:        const struct InterfaceReq*const send_req,
    zmq_pgm/src/ZmqPGMSocket_.hh:206:        const socklen_t send_req_len,
    zmq_pgm/src/ZmqPGMSocket_.hh:207:        const struct InterfaceReq*const recv_req,
    zmq_pgm/src/ZmqPGMSocket_.hh:208:        const socklen_t recv_req_len,
      socket->spmr_expiry = ZmqPGM_MSECS(250);
      socket->nak_bo_ivl = ZmqPGM_MSECS(20);
      socket->nak_rpt_ivl = socket->nak_rdata_ivl = ZmqPGM_MSECS(100);
      socket->nak_data_retries = socket->nak_ncf_retries = 5;
    
      PGMImpl::SockAddr addr{};
      addr.sa_port = cf.port;
      PGMImpl::InterfaceReq iface{};
      iface.ir_interface = group.gsr_interface;
      iface.ir_address = group.gsr_addr;
      if (!addr.sa_addr.gsi.create_from_hostname(nullptr) ||
          !socket->bind_interfaces(&addr, sizeof(addr), &iface, sizeof(iface),
        &iface, sizeof(iface), nullptr) ||
          !socket->configureGroups(group, m_addr->recvGroups[0]))
        return false;
      m_datagramAllocator = mx->allocator<Zi::IOBufType::Rx, ZiIOBuf, 2048,
        ZiIOBuf_DefltAlign, ZuStringT<"Zmq.PGM.DatagramRx">>();
      if (m_udpPort)
        socket->wireAllocator = mx->allocator<Zi::IOBufType::TxUDP, ZiIOBuf, 2048,
    45:| `indextoaddr.c` | `ZmqPGMIndexToAddr.cc` |
    46:| `indextoname.c` | `ZmqPGMIndexToName.cc` |
    80:| `include/impl/indextoaddr.h` | `ZmqPGMIndexToAddr_.hh` |
    81:| `include/impl/indextoname.h` | `ZmqPGMIndexToName_.hh` |
    - [007 · Hub cache-line alignment](007_hub_alignment/index.md) · 2026-12-22
    - [008 · OpenPGM source layout and licensing](008_openpgm_layout/index.md) · 2026-12-22
    - [009 · OpenPGM build configuration](009_pgm_build_config/index.md) · 2026-12-22
    - [010 · PGM memory and interface lookup](010_pgm_interface_lookup/index.md) · 2026-12-22
     M arc/zmq/index.md
     M zi/src/CMakeLists.txt
     M zi/test/ZiPlatformTest.cc
     M zmq_pgm/PROVENANCE.md
     M zmq_pgm/README.md
     M zmq_pgm/src/CMakeLists.txt
     M zmq_pgm/src/ZmqPGM.cc
     M zmq_pgm/src/ZmqPGMCPU.cc
     M zmq_pgm/src/ZmqPGMChecksum.cc
     D zmq_pgm/src/ZmqPGMConfig.hh.in
     M zmq_pgm/src/ZmqPGMEngine.cc
     M zmq_pgm/src/ZmqPGMError.cc
     M zmq_pgm/src/ZmqPGMFramework_.hh
     M zmq_pgm/src/ZmqPGMGSI.cc
     M zmq_pgm/src/ZmqPGMGaloisTables.cc
    ✓ • 0ms

## Activity

    $ sed -n '988,1044p;1195,1349p' zmq_pgm/src/ZmqPGMIF.cc; sed -n '129,186p;272,305p' zmq_pgm/src/ZmqPGMSocket.cc; sed -n '197,213p' zmq_pgm/src/ZmqPGMSocket_.hh; rg -n 'bind_interfaces|HAS_IR_ADDRESS|\bsockaddrlen\b|\bsockaddr->' zmq_pgm/src; git diff -- zmq_pgm/src/ZmqPGM.cc | head -45; cat zmq_pgm/src/ZmqPGMGetNodeAddr.cc | tail -40; ls build/mq/bin/ZmqPGMTest
        for (auto field : groupTokens(ZuCSpan{entity, entity ? strlen(entity) : 0})) {
            ZtString<> token = field;
            if (parse_group (AF_UNSPEC, token, (struct sockaddr*)&ss,
              NULL /* ignore error */))
            {
    
                *address_family = ss.ss_family;
                return true;
            }
        }
    
        return false;
    }
    
    /* Resolve an entity parameter into a list of gsr entries by the specified
     * address family and interface.
     */
    
    static bool
    resolve_gsr_from_entity(int family, const char* entity, Groups& groups, Error** error)
    {
        for (auto field : groupTokens(ZuCSpan{entity, entity ? strlen(entity) : 0})) {
            ZtString<> token = field;
            GroupSourceReq group{};
            auto address = reinterpret_cast<sockaddr*>(&group.gsr_group);
            if (!parse_group(family, token, address, error)) return false;
            memcpy(&group.gsr_source, &group.gsr_group, sockaddrLen(address));
            groups.push(group);
        }
        return true;
    }
    
    static void
    bind_gsr_to_interface(Groups& groups, const InterfaceSpec& ir)
    {
        for (auto& group : groups) {
            group.gsr_interface = ir.ir_interface;
            memcpy(&group.gsr_addr, &ir.ir_addr,
                sockaddrLen(reinterpret_cast<const sockaddr*>(&ir.ir_addr)));
        }
    }
    
    static auto describeGroups(const Groups& groups)
    {
        ZtString<ZtStringHeapID<"Zmq.PGM.GroupText">> result;
        for (const auto& group : groups) {
            char text[1024];
            gsrToString(&group, text, sizeof(text));
            if (result) result << ", ";
            result << "{ " << text << " }";
        }
        return result;
    }
    
    /* given an interface resolve the intended address family.
     */
    
        Interfaces&        interface_list,
        Groups&            recv_list,
        Error** __restrict__    error
        )
    {
    /* pre-conditions */
        ZmAssert(AF_INET == family || AF_INET6 == family || AF_UNSPEC == family);
    
        ZmAssert(!recv_list);
    
        ZmqPGM_LOG_DEBUG
          ("parse_receive_entity (family:%s entity:%s%s%s interface_list:%p recv_list:%p "
          "error:%p)",
            familyString (family),
            entity ? "\"":"", entity ? entity : "(null)", entity ? "\"":"",
            (const void*)&interface_list,
            (const void*)&recv_list,
            (const void*)error);
    
    /* resolve address family from given parameters. */
        if (AF_UNSPEC == family) {
            if (!resolve_af_from_entity (entity, &family)) {
                ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_CONFIGURATION,
                  "Cannot resolve address family from entity parameter \"%s\".", entity ?
                  entity : "");
            } else {
                ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_CONFIGURATION,
                  "Resolved entity parameter \"%s\" as %s.",
                    entity ? entity : "",
                    familyString (family));
            }
        }
        if (AF_UNSPEC == family) {
            auto ir = &interface_list[0];
            if (!resolve_af_from_interface (ir, &family)) {
                [[maybe_unused]] char s[InterfaceTextSize];
                ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_CONFIGURATION,
                  "Cannot resolve address family from interface parameter { %s }.",
                    interface_req_to_string (ir, s, sizeof (s)));
            } else {
                [[maybe_unused]] char s[InterfaceTextSize];
                ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_CONFIGURATION,
                  "Resolved interface parameter as { %s }.",
                    interface_req_to_string (ir, s, sizeof (s)));
            }
        }
    /* final attempt defaulting to the primary node address. */
        if (AF_UNSPEC == family) {
            if (!resolve_af_from_node (&family, error)) {
                prefixError (error,
                        ZmqPGM_TR("Node primary address family cannot be "
                          "determined: "));
                return false;
            } else {
                ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_CONFIGURATION,
                  "Resolved primary node as %s.",
                    familyString (family));
            }
        }
    
    /* if the interface in the network parameter is non-unique */
        if (AF_UNSPEC == interface_list[0].ir_addr.ss_family) {
            if (!resolve_interface (family, &interface_list[0], error)) {
                prefixError (error,
                        ZmqPGM_TR("Cannot resolve interface: "));
                return false;
            } else {
                [[maybe_unused]] char s[InterfaceTextSize];
                ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_CONFIGURATION,
                  "Resolved interface as { %s }.",
                    interface_req_to_string (&interface_list[0], s, sizeof (s)));
            }
        }
    
        if (NULL == entity) {
            GroupSourceReq group{};
            auto* gsr = &group;
            gsr->gsr_interface = interface_list[0].ir_interface;
            if (!set_default_multicast_group (family, (struct sockaddr*)&gsr->gsr_group)) {
                setError (error,
                        ZmqPGM_ERROR_DOMAIN_IF,
                        ZmqPGM_ERROR_INVAL,
                        ZmqPGM_TR("Invalid address family %d"),
                        family);
                return false;
            } else {
                char s[INET6_ADDRSTRLEN];
                if (0 != sockaddrNtop ((struct sockaddr*)&gsr->gsr_group, s, sizeof (s)))
                    s[0] = 0;
                ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_CONFIGURATION,
                  "Setting default multicast group \"%s\".", s);
            }
    /* ASM: source = group */
            memcpy (&gsr->gsr_source, &gsr->gsr_group, sockaddrLen ((struct
              sockaddr*)&gsr->gsr_group));
            recv_list.push(group);
        } else {
            if (!resolve_gsr_from_entity (family, entity, recv_list, error)) {
                prefixError (error,
                        ZmqPGM_TR("Cannot resolve entity: "));
                return false;
            }
            ZmqPGM_TRACE(ZmqPGM_LOG_ROLE_CONFIGURATION, "Resolved entity \"%s\" to [%s].",
                entity, static_cast<const char*>(describeGroups(recv_list)));
        }
    
        bind_gsr_to_interface(recv_list, interface_list[0]);
    
        return true;
    }
    
    static
    bool
    parse_send_entity (
        int            family,        /* AF_UNSPEC | AF_INET | AF_INET6 */
        const char*   __restrict__    entity,        /* null = empty entity */
        Interfaces&        interface_list,
        Groups&            recv_list,
        Groups&            send_list,
        Error** __restrict__    error
        )
    {
    /* pre-conditions */
        ZmAssert(AF_INET == family || AF_INET6 == family || AF_UNSPEC == family);
    
        ZmAssert(recv_list);
    
        ZmAssert(!send_list);
    
        ZmqPGM_LOG_DEBUG
          ("parse_send_entity (family:%s entity:%s%s%s interface_list:%p recv_list:%p "
          "send_list:%p error:%p)",
            familyString (family),
            entity ? "\"":"", entity ? entity : "(null)", entity ? "\"":"",
            (const void*)&interface_list,
            (const void*)&recv_list,
            (const void*)&send_list,
            (const void*)error);
    
        GroupSourceReq group{};
        auto* send_gsr = &group;
        const struct InterfaceSpec* primary_interface = &interface_list[0];
    
        if (!entity) {
            send_list.push(recv_list[0]);
            return true;
        }
    
    /* default send object */
        send_gsr->gsr_interface = primary_interface->ir_interface;
        memcpy (&send_gsr->gsr_addr, &primary_interface->ir_addr,
          sockaddrLen ((const struct sockaddr*)&primary_interface->ir_addr));
        if (!parse_group (family, entity, (struct sockaddr*)&send_gsr->gsr_group, error))
        {
            prefixError (error,
        return delay;
    }
    
    bool
    Socket::bind_interfaces(
        const struct SockAddr*const __restrict__ sockaddr,
        const socklen_t                   sockaddrlen,
        const struct InterfaceReq*const send_req,
          /* only use gr_interface and gr_group::sin6_scope */
        const socklen_t                   send_req_len,
        const struct InterfaceReq*const recv_req,
        const socklen_t                   recv_req_len,
        Error**              __restrict__ error            /* maybe NULL */
        )
    {
        if (!(NULL != sockaddr)) return false;
        if (!(0 != sockaddrlen)) return false;
        if (sockaddr->sa_addr.sport && sockaddr->sa_addr.sport == sockaddr->sa_port) return false;
        if (!(NULL != send_req)) return false;
        if (!(sizeof(struct InterfaceReq) == send_req_len)) return false;
        if (!(NULL != recv_req)) return false;
        if (!(sizeof(struct InterfaceReq) == recv_req_len)) return false;
    
        if (lock.trylock())
            return false;
        if (is_bound ||
            is_destroyed)
        {
            lock.unlock();
            return false;
        }
    
    /* sanity checks on state */
        if (max_tpdu < (sizeof(struct Ip) + sizeof(struct Header))) {
            setError (error,
                       ZmqPGM_ERROR_DOMAIN_SOCKET,
                       ZmqPGM_ERROR_FAILED,
                       ZmqPGM_TR("Invalid maximum TPDU size."));
            lock.unlock();
            return false;
        }
        if (can_send_data) {
            if (ZuUnlikely(0 == spm_ambient_interval)) {
                setError (error,
                           ZmqPGM_ERROR_DOMAIN_SOCKET,
                           ZmqPGM_ERROR_FAILED,
                           ZmqPGM_TR("SPM ambient interval not configured."));
                lock.unlock();
                return false;
            }
            if (ZuUnlikely(0 == heartbeat.length())) {
                setError (error,
                           ZmqPGM_ERROR_DOMAIN_SOCKET,
                           ZmqPGM_ERROR_FAILED,
                           ZmqPGM_TR("SPM heartbeat interval not configured."));
                lock.unlock();
                return false;
            }
                           ZmqPGM_ERROR_FAILED,
                           ZmqPGM_TR("NAK_NCF_RETRIES not configured."));
                lock.unlock();
                return false;
            }
        }
    
        ZmqPGM_LOG_DEBUG
          ("bind3 (sock:%p sockaddr:%p sockaddrlen:%u send-req:%p send-req-len:%u recv-req:%p "
          "recv-req-len:%u error:%p)",
             (const void*)this, (const void*)sockaddr, (unsigned)sockaddrlen,
               (const void*)send_req, (unsigned)send_req_len, (const void*)recv_req,
               (unsigned)recv_req_len, (const void*)error);
    
        tsi = sockaddr->sa_addr;
        dport = sockaddr->sa_port;
        if (!tsi.sport) {
            do {
                tsi.sport = rand_.randInt(UINT16_MAX - 1);
            } while (tsi.sport == dport);
        }
    
    /* pseudo-random number generator for back-off intervals */
    
    /* PGM Children support of POLLs requires 32-bit random node identifier RAND_NODE_ID */
        if (can_recv_data) {
            rand_node_id = rand_.randInt();
        }
    
    /* determine IP header size for rate regulation engine & stats */
        iphdr_len = (AF_INET == family) ? sizeof(struct Ip) : sizeof(struct Ip6Hdr);
        ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_NETWORK,"Assuming IP header size of %zu bytes", iphdr_len);
    
        if (udp_encap_ucast_port) {
        void timer_unlock() { if (can_send_data) timer_mutex.unlock(); }
    
        static Socket* create(sa_family_t family);
        ~Socket();
        bool configureGroups(const GroupSourceReq &send, const GroupSourceReq &receive);
        Time sendDelay(bool receive);
        bool bind_interfaces(
            const struct SockAddr*const __restrict__ sockaddr,
            const socklen_t sockaddrlen,
            const struct InterfaceReq*const send_req,
            const socklen_t send_req_len,
            const struct InterfaceReq*const recv_req,
            const socklen_t recv_req_len,
            Error** __restrict__ error);
        bool connect_group(Error** __restrict__ error);
        size_t source_max_tsdu(const bool can_fragment) const;
        bool schedule_proactive_nak(uint32_t nak_tg_sqn);
    zmq_pgm/src/ZmqPGM.cc:119:      !socket->bind_interfaces(&addr, sizeof(addr), &iface, sizeof(iface),
    zmq_pgm/src/ZmqPGMSocket.hh:76:#define    ZmqPGM_HAS_IR_ADDRESS    1
    zmq_pgm/src/ZmqPGMSocket.cc:133:Socket::bind_interfaces(
    zmq_pgm/src/ZmqPGMSocket.cc:135:    const socklen_t                   sockaddrlen,
    zmq_pgm/src/ZmqPGMSocket.cc:145:    if (!(0 != sockaddrlen)) return false;
    zmq_pgm/src/ZmqPGMSocket.cc:146:    if (sockaddr->sa_addr.sport && sockaddr->sa_addr.sport == sockaddr->sa_port) return false;
    zmq_pgm/src/ZmqPGMSocket.cc:280:      ("bind3 (sock:%p sockaddr:%p sockaddrlen:%u send-req:%p send-req-len:%u recv-req:%p "
    zmq_pgm/src/ZmqPGMSocket.cc:282:         (const void*)this, (const void*)sockaddr, (unsigned)sockaddrlen,
    zmq_pgm/src/ZmqPGMSocket.cc:286:    tsi = sockaddr->sa_addr;
    zmq_pgm/src/ZmqPGMSocket.cc:287:    dport = sockaddr->sa_port;
    zmq_pgm/src/ZmqPGMSocket_.hh:203:    bool bind_interfaces(
    zmq_pgm/src/ZmqPGMSocket_.hh:205:        const socklen_t sockaddrlen,
    diff --git a/zmq_pgm/src/ZmqPGM.cc b/zmq_pgm/src/ZmqPGM.cc
    index 34faa6860..b49baf3fa 100644
    --- a/zmq_pgm/src/ZmqPGM.cc
    +++ b/zmq_pgm/src/ZmqPGM.cc
    @@ -93,6 +93,7 @@ bool PGM::init(Hub *hub, const ZfCf::AnyNode *config, ZiMultiplex *mx)
       auto &group = m_addr->sendGroups[0];
       auto socket = m_socket = PGMImpl::Socket::create(group.gsr_group.ss_family);
       socket->udp_encap_ucast_port = socket->udp_encap_mcast_port = cf.udp;
    +  socket->appAllocator = hub->allocator();
       socket->max_tpdu = 1500;
       socket->txw_sqns = socket->rxw_sqns = cf.window;
       socket->txw_max_rte = cf.rate;
     * License along with this library; if not, write to the Free Software
     * Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
     */
    
    #include "ZmqPGMI18n_.hh"
    #include "ZmqPGMFramework_.hh"
    
    namespace Zmq::PGMImpl {
    
    bool getMulticastEnabledNodeAddr(
      sa_family_t family, sockaddr *addr, socklen_t size, Error **error)
    {
      ifaddrs *list;
      if (!getIfAddrs(&list, error)) return false;
      const sockaddr *selected = nullptr;
      for (auto i = list; i; i = i->ifa_next) {
        auto ip = i->ifa_addr;
        if (!ip || !(i->ifa_flags & IFF_UP) || !(i->ifa_flags & IFF_MULTICAST) ||
            (i->ifa_flags & IFF_LOOPBACK)) continue;
        if (ip->sa_family != AF_INET && ip->sa_family != AF_INET6) continue;
        if (family != AF_UNSPEC && family != ip->sa_family) continue;
        if (sockaddrLen(ip) > size) continue;
        if (ip->sa_family == AF_INET6 &&
            IN6_IS_ADDR_LINKLOCAL(&reinterpret_cast<sockaddr_in6 *>(ip)->sin6_addr)) {
          if (!selected) selected = ip;
          continue;
        }
        selected = ip;
        break;
      }
      bool found = selected != nullptr;
      if (found) memcpy(addr, selected, sockaddrLen(selected));
      freeifaddrs(list);
      if (!found)
        setError(error, ZmqPGM_ERROR_DOMAIN_IF, ZmqPGM_ERROR_NODEV,
          ZmqPGM_TR("No multicast-capable interface for the requested address family"));
      return found;
    }
    
    } // namespace Zmq::PGMImpl
    build/mq/bin/ZmqPGMTest
    ✓ • 0ms

## Activity

    $ sed -n '1338,1407p;1505,1572p' zmq_pgm/src/ZmqPGMIF.cc; sed -n '325,368p' zmq_pgm/src/ZmqPGMSocket.cc; rg -n 'send_addr|configureGroups|group.gsr' zmq_pgm/src/ZmqPGMSocket.cc; git diff -- zmq_pgm/src/ZmqPGMSocket.cc | head -95; rg 'ZmqPGMIndexTo|ifIndexto|bind_interfaces' zmq_pgm --glob '!**/ext/**'
        if (!entity) {
            send_list.push(recv_list[0]);
            return true;
        }
    
    /* default send object */
        send_gsr->gsr_interface = primary_interface->ir_interface;
        memcpy (&send_gsr->gsr_addr, &primary_interface->ir_addr,
          sockaddrLen ((const struct sockaddr*)&primary_interface->ir_addr));
        if (!parse_group (family, entity, (struct sockaddr*)&send_gsr->gsr_group, error))
        {
            prefixError (error,
                    ZmqPGM_TR("Unresolvable send entity %s%s%s: "),
                    entity ? "\"":"", entity ? entity : "(null)", entity ? "\"":"");
    
            if (NULL != error)
                ZmqPGM_LOG_DEBUG ("parse_send_entity() failed: %s",
                  (*error)->message.ndata());
            return false;
        }
    
    /* check if we can now resolve the source interface by address family of the send group */
        if (AF_UNSPEC == primary_interface->ir_addr.ss_family)
        {
            if (primary_interface->ir_name[0] != '\0')
            {
                struct InterfaceSpec ir;
                if (!parse_interface (send_gsr->gsr_group.ss_family,
                  primary_interface->ir_name, &ir, error))
                {
                    prefixError (error,
                            ZmqPGM_TR("Unique address cannot be determined "
                              "for interface %s%s%s: "),
                            primary_interface->ir_name[0] ? "\"":
                              "", primary_interface->ir_name[0] ?
                              primary_interface->ir_name :
                              "(null)",
                            primary_interface->ir_name[0] ? "\"" : "");
    
                    if (NULL != error)
                        ZmqPGM_LOG_DEBUG ("parse_send_entity() failed: %s",
                          (*error)->message.ndata());
                    return false;
                }
    
                send_gsr->gsr_interface = ir.ir_interface;
                ((struct sockaddr_in6*)&send_gsr->gsr_group)->sin6_scope_id =
                  sockaddrScopeId ((struct sockaddr*)&ir.ir_addr);
                memcpy (&send_gsr->gsr_addr, &ir.ir_addr,
                  sockaddrLen ((struct sockaddr*)&ir.ir_addr));
            }
        }
    
    /* ASM: source = group */
        memcpy (&send_gsr->gsr_source, &send_gsr->gsr_group, sockaddrLen ((struct
          sockaddr*)&send_gsr->gsr_group));
    
    /* scoped multicast groups are invalid on Windows */
    #ifdef _WIN32
        if (AF_INET6 == send_gsr->gsr_group.ss_family) {
            ((struct sockaddr_in6*)&send_gsr->gsr_group)->sin6_scope_id = 0;
        }
    #endif
    
        send_list.push(group);
        ZmqPGM_LOG_DEBUG("parse_send_entity() evaluated as [%s].",
            static_cast<const char*>(describeGroups(send_list)));
        return true;
    }
    
            switch (ec++) {
            case ENTITY_INTERFACE:
                if (parse_interface_entity (family, entity, source_list, &sub_error))
                    break;
                if (!(sub_error && ZmqPGM_ERROR_XDEV == sub_error->code))
                {
    /* fall through on multicast */
                    if (!(sub_error && ZmqPGM_ERROR_NOTUNIQ == sub_error->code))
                    {
                        propagateError (error, sub_error);
                        goto free_lists;
                    }
                    clearError (&sub_error);
    
    /* FIXME: too many interfaces */
                    if (source_list.length() > 1) {
                        setError (error,
                                 ZmqPGM_ERROR_DOMAIN_IF,
                                 ZmqPGM_ERROR_INVAL,
                                 ZmqPGM_TR("Send group list contains more "
                                   "than one entity."));
                        goto free_lists;
                    }
                    break;
                }
                clearError (&sub_error);
                source_list.clear();
                if (!parse_interface_entity (family, NULL, source_list, &sub_error) &&
                    !(sub_error && ZmqPGM_ERROR_NOTUNIQ == sub_error->code))
                {
                    propagateError (error, sub_error);
                    goto free_lists;
                }
                ec++;
                /* fallthrough */
    
            case ENTITY_RECEIVE:
                if (!parse_receive_entity (family, entity, source_list, recv_list, error))
                    goto free_lists;
                break;
    
            case ENTITY_SEND:
                if (!parse_send_entity (family, entity, source_list, recv_list, send_list,
                  error))
                    goto free_lists;
                break;
    
            default:
                setError(error, ZmqPGM_ERROR_DOMAIN_IF, ZmqPGM_ERROR_INVAL,
                    ZmqPGM_TR("Network contains more than three entities."));
                goto free_lists;
            }
        }
    
        while (ec <= ENTITY_SEND)
        {
            switch (ec++) {
            case ENTITY_INTERFACE:
                if (!parse_interface_entity (family, NULL, source_list, error))
                    goto free_lists;
                break;
    
            case ENTITY_RECEIVE:
                if (!parse_receive_entity (family, NULL, source_list, recv_list, error))
                    goto free_lists;
                break;
    
            case ENTITY_SEND:
                        TxWindow::create(&tsi,
                                0,            /* MAX_TPDU */
                                txw_sqns,        /* TXW_SQNS */
                                0,            /* TXW_SECS */
                                0,            /* TXW_MAX_RTE */
                                use_ondemand_parity ||
                                  use_proactive_parity,
                                rs_n,
                                rs_k) :
                        TxWindow::create(&tsi,
                                max_tpdu,        /* MAX_TPDU */
                                0,            /* TXW_SQNS */
                                txw_secs,        /* TXW_SECS */
                                txw_max_rte,    /* TXW_MAX_RTE */
                                use_ondemand_parity ||
                                  use_proactive_parity,
                                rs_n,
                                rs_k);
            ZmAssert(NULL != window);
            window->appAllocator = appAllocator;
        }
    
    /* create peer list */
        if (can_recv_data) peerIndex = new PeerIndex{};
    
    /* The source address is carried in SPMs. Binding and membership belong to Zi. */
        if (send_req->ir_address.ss_family == family)
            send_addr = send_req->ir_address;
        else if (!ifIndextoaddr(send_req->ir_interface, family, send_req->ir_scope_id,
                reinterpret_cast<struct sockaddr*>(&send_addr), error)) {
            lock.unlock();
            return false;
        }
        auto addr = reinterpret_cast<struct sockaddr*>(&send_addr);
        bool wildcard = family == AF_INET ?
            !reinterpret_cast<sockaddr_in*>(addr)->sin_addr.s_addr :
            !memcmp(&reinterpret_cast<sockaddr_in6*>(addr)->sin6_addr, &in6addr_any,
                sizeof(in6addr_any));
        if (wildcard && !getMulticastEnabledNodeAddr(family, addr, sizeof(send_addr), error)) {
            lock.unlock();
            return false;
        }
    
    /* rx to nak processor notify channel */
    99:Socket::configureGroups(const GroupSourceReq &send, const GroupSourceReq &receive)
    352:        send_addr = send_req->ir_address;
    354:            reinterpret_cast<struct sockaddr*>(&send_addr), error)) {
    358:    auto addr = reinterpret_cast<struct sockaddr*>(&send_addr);
    363:    if (wildcard && !getMulticastEnabledNodeAddr(family, addr, sizeof(send_addr), error)) {
    diff --git a/zmq_pgm/src/ZmqPGMSocket.cc b/zmq_pgm/src/ZmqPGMSocket.cc
    index 4b06ceec2..76519ca66 100644
    --- a/zmq_pgm/src/ZmqPGMSocket.cc
    +++ b/zmq_pgm/src/ZmqPGMSocket.cc
    @@ -20,9 +20,6 @@
      * Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
      */
    
    -#ifdef ZmqPGM_HAVE_CONFIG
    -#    include <ZmqPGMConfig.hh>
    -#endif
     #include <errno.h>
     #include <stdio.h>
     #include "ZmqPGMI18n_.hh"
    @@ -79,11 +76,6 @@ Socket::~Socket()
         if (is_controlled_spm) rate_control.destroy();
         if (is_controlled_odata) odata_rate_control.destroy();
         if (is_controlled_rdata) rdata_rate_control.destroy();
    -    if (rx_buffer) {
    -        ZmqPGM_LOG_DEBUG ("freeing receive buffer.");
    -        rx_buffer->release();
    -        rx_buffer = NULL;
    -    }
         ZmqPGM_LOG_DEBUG ("freeing sock locks.");
    
    
    @@ -349,6 +341,7 @@ Socket::bind_interfaces(
                                 rs_n,
                                 rs_k);
             ZmAssert(NULL != window);
    +        window->appAllocator = appAllocator;
         }
    
     /* create peer list */
    @@ -401,9 +394,6 @@ Socket::bind_interfaces(
             }
         }
    
    -/* allocate first incoming packet buffer */
    -    rx_buffer = PacketBuf::alloc(0);
    -
     /* bind complete */
         is_bound = true;
    
    zmq_pgm/PROVENANCE.md:| `indextoaddr.c` | `ZmqPGMIndexToAddr.cc` |
    zmq_pgm/PROVENANCE.md:| `indextoname.c` | `ZmqPGMIndexToName.cc` |
    zmq_pgm/PROVENANCE.md:| `include/impl/indextoaddr.h` | `ZmqPGMIndexToAddr_.hh` |
    zmq_pgm/PROVENANCE.md:| `include/impl/indextoname.h` | `ZmqPGMIndexToName_.hh` |
    zmq_pgm/src/ZmqPGMIndexToAddr.cc:ifIndextoaddr (
    zmq_pgm/src/ZmqPGM.cc:      !socket->bind_interfaces(&addr, sizeof(addr), &iface, sizeof(iface),
    zmq_pgm/src/ZmqPGMSocket.cc:Socket::bind_interfaces(
    zmq_pgm/src/ZmqPGMSocket.cc:    else if (!ifIndextoaddr(send_req->ir_interface, family, send_req->ir_scope_id,
    zmq_pgm/src/ZmqPGMIndexToName.cc:ifIndextoname (
    zmq_pgm/src/ZmqPGMIndexToName_.hh:#ifndef ZmqPGMIndexToName__HH
    zmq_pgm/src/ZmqPGMIndexToName_.hh:#define ZmqPGMIndexToName__HH
    zmq_pgm/src/ZmqPGMIndexToName_.hh: char* ifIndextoname (unsigned, char*);
    zmq_pgm/src/ZmqPGMIndexToName_.hh:#endif /* ZmqPGMIndexToName__HH */
    zmq_pgm/src/ZmqPGMIndexToAddr_.hh:#ifndef ZmqPGMIndexToAddr__HH
    zmq_pgm/src/ZmqPGMIndexToAddr_.hh:#define ZmqPGMIndexToAddr__HH
    zmq_pgm/src/ZmqPGMIndexToAddr_.hh: bool ifIndextoaddr (const unsigned, const sa_family_t, const uint32_t,
    zmq_pgm/src/ZmqPGMIndexToAddr_.hh:#endif /* ZmqPGMIndexToAddr__HH */
    zmq_pgm/src/ZmqPGMFramework_.hh:#include "ZmqPGMIndexToAddr_.hh"
    zmq_pgm/src/ZmqPGMFramework_.hh:#include "ZmqPGMIndexToName_.hh"
    zmq_pgm/src/ZmqPGMSocket_.hh:    bool bind_interfaces(
    zmq_pgm/src/CMakeLists.txt:  ZmqPGMIndexToAddr.cc
    zmq_pgm/src/CMakeLists.txt:  ZmqPGMIndexToName.cc
    ✓ • 0ms

## Activity

    $ sed -n '96,117p' zmq_pgm/src/ZmqPGMSocket.cc; sed -n '774,800p;1132,1169p' zmq_pgm/src/ZmqPGMIF.cc; ps -C ninja -o args= | head; rg -n 'ZmqPGMIndexTo|ifIndexto|InterfaceReq|bind_interfaces' zmq_pgm/test zmq_pgm/itest; ls -d build/mq* | head; tail -3 arc/zmq/index.md
    }
    
    bool
    Socket::configureGroups(const GroupSourceReq &send, const GroupSourceReq &receive)
    {
        if (send.gsr_group.ss_family != family || receive.gsr_group.ss_family != family)
            return false;
        send_gsr.gsr_interface = send.gsr_interface;
        send_gsr.gsr_group = send.gsr_group;
        recv_gsr_len = 1;
        recv_gsr[0].gsr_interface = receive.gsr_interface;
        recv_gsr[0].gsr_group = recv_gsr[0].gsr_source = receive.gsr_group;
        if (udp_encap_mcast_port) {
            auto port = htons(udp_encap_mcast_port);
            for (auto group : {&send_gsr.gsr_group, &recv_gsr[0].gsr_group}) {
                if (family == AF_INET)
                    reinterpret_cast<sockaddr_in*>(group)->sin_port = port;
                else
                    reinterpret_cast<sockaddr_in6*>(group)->sin6_port = port;
            }
        }
        return true;
    skip_inet_network:
    
    /* check interface name */
            if (namedIndex)
            {
                ir->ir_flags = ifa->ifa_flags;
    /* skip loopback and non-multicast capable devices */
                if ((ir->ir_flags & IFF_LOOPBACK) || !(ir->ir_flags & IFF_MULTICAST))
                    continue;
    
                interface_matches++;
                ir->ir_interface = ifindex;
                strncpyS (ir->ir_name, IF_NAMESIZE, ifa->ifa_name, _TRUNCATE);
                if (1 == interface_matches) {
                    memcpy (&ir->ir_addr, ifa->ifa_addr, sockaddrLen (ifa->ifa_addr));
                } else {
    /* one of many addresses, leave address undetermined. */
                    memset (&ir->ir_addr, 0, sizeof (struct sockaddr_storage));
                }
                continue;
            }
        }
    
        if (0 == interface_matches) {
            setError (error,
                     ZmqPGM_ERROR_DOMAIN_IF,
                     ZmqPGM_ERROR_NODEV,
                return true;
            }
        }
        else
        {
            ZmqPGM_LOG_DEBUG
              ("Resolving interface \"%s\" with node address multicast group family %s.",
                ir->ir_name,
                familyString (address_family));
            struct InterfaceSpec resolved_interface;
            if (!parse_interface (address_family, ir->ir_name, &resolved_interface, error))
            {
                prefixError (error,
                        ZmqPGM_TR("Unique address cannot be determined for "
                          "interface %s%s%s: "),
                        ir->ir_name[0] ? "\"" : "", ir->ir_name[0] ? ir->ir_name :
                          "(null)", ir->ir_name[0] ? "\"" : "");
                if (NULL != error)
                    ZmqPGM_LOG_DEBUG ("resolve_interface() failed: %s",
                      (*error)->message.ndata());
            }
            else
            {
                {
                    char s[INET6_ADDRSTRLEN];
                    if (0 != sockaddrNtop ((struct
                      sockaddr*)&resolved_interface.ir_addr, s, sizeof(s)))
                        s[0] = 0;
                    ZmqPGM_LOG_DEBUG ("Interface \"%s\" detected as \"%s\".",
                      ir->ir_name[0] ? ir->ir_name : "", s);
                }
                ir->ir_interface = resolved_interface.ir_interface;
                memcpy (&ir->ir_addr, &resolved_interface.ir_addr,
                  sockaddrLen ((struct sockaddr*)&resolved_interface.ir_addr));
                return true;
            }
        }
    
    build/mq
    build/mq-alone
    build/mq-provider
    build/mq-sdk.FJYG8u
    build/mq-sdk.FO86ur
    build/mq-sdk.J52g3M
    build/mq-sdk.PQdLz2
    build/mq-sdk.rZZF1H
    build/mq-sdk.sC7RbG
    build/mq-sdk.zJULMV
    - [008 · OpenPGM source layout and licensing](008_openpgm_layout/index.md) · 2026-12-22
    - [009 · OpenPGM build configuration](009_pgm_build_config/index.md) · 2026-12-22
    - [010 · PGM memory and interface lookup](010_pgm_interface_lookup/index.md) · 2026-12-22
    ✓ • 0ms

## User

also delete `ZmqPGMInet*` - use Z facilities

## Assistant

I’ll trace the `ZmqPGMInet*` callers and check which Z APIs cover address parsing, network masks, and IPv6 scopes.

## Activity

    $ ls zmq_pgm/src/ZmqPGMInet*; cat zmq_pgm/src/ZmqPGMInetNetwork.cc | sed -n '25,330p'; cat zmq_pgm/src/ZmqPGMInetLnaOf.cc | tail -60; rg 'inetNetwork|sa6Network|inet6Network|inetLnaof|inet6Lnaof|ZmqPGMInet' zmq_pgm/src; rg -n 'prefix|mask|network|subnet|cidr|scope' zi/src/ZiIP.hh; rg -n 'class Zi.*(Net|CIDR|Prefix)|struct Zi.*(Net|CIDR|Prefix)|ZiIP::parse\(' zi/src zpkt/src zutcp/src | head -42; tail -7 /tmp/pgm-index-removal.log
    zmq_pgm/src/ZmqPGMInetLnaOf.cc
    zmq_pgm/src/ZmqPGMInetLnaOf_.hh
    zmq_pgm/src/ZmqPGMInetNetwork.cc
    zmq_pgm/src/ZmqPGMInetNetwork_.hh
    #include "ZmqPGMFramework_.hh"
    
    namespace Zmq::PGMImpl {
    
    //#define INET_NETWORK_DEBUG
    
    /* locals */
    
    static bool
    scanPrefix(const char* text, unsigned max, unsigned& value)
    {
        while (*text == '0') ++text;
        const auto span = ZuCSpan(text, strlen(text));
        if (!span || span.length() > 3 || span[0] < '1' || span[0] > '9') return false;
        return Zu_nscan<>::atou(value, span.data(), span.length()) == span.length() &&
            value && value <= max;
    }
    
    static uint32_t cidr_to_netmask (const unsigned) ;
    
    
    /* calculate IPv4 netmask from network size, returns address in
     * host byte order.
     */
    
    static
    uint32_t
    cidr_to_netmask (
        const unsigned    cidr
        )
    {
        return cidr ? UINT32_MAX << (32 - cidr) : 0;
    }
    
    
    /* Converts a numbers-and-dots notation string into a network number in
     * host order.
     * Note parameters and return value differs from inet_network().  This
     * function will not interpret octal numbers, preceeded with a 0, or
     * hexadecimal numbers, preceeded by 0x.
     *
     * 127        => 127.0.0.0
     * 127.1/8    => 127.0.0.0    -- 127.1.0.0
     *                                 inet_addr() would be 127.0.0.1
     *                                 inet_network() would be 0.0.127.1
     *
     * returns 0 on success, returns -1 on invalid address.
     */
    
    int                    /* return type to match inet_network() */
    inetNetwork (
        const char*    __restrict__ s,
        struct in_addr*    __restrict__ in
        )
    {
        const char    *p = s;
        unsigned     val = 0;
        int         shift = 24;
    
        if (!(NULL != s)) return -1;
        if (!(NULL != in)) return -1;
    
        ZmqPGM_LOG_DEBUG ("pgm_inet_network (s:\"%s\" in:%p)",
             s, (const void*)in);
    
        in->s_addr = INADDR_ANY;
    
        while (*p)
        {
            if (isdigit (*p)) {
                val = 10 * val + (*p - '0');
            } else if (*p == '.' || *p == 0) {
                if (val > 0xff)
                    goto default_none;
    
    //g_trace ("elem %i", val);
    
                in->s_addr |= val << shift;
                val = 0;
                shift -= 8;
                if (shift < 0 && *p != 0)
                    goto default_none;
    
            } else if (*p == '/') {
                if (val > 0xff)
                    goto default_none;
    //g_trace ("elem %i", val);
                in->s_addr |= val << shift;
                if (!scanPrefix(p + 1, 32, val)) goto default_none;
    //g_trace ("bit mask %i", val);
    
    /* zero out host bits */
                const struct in_addr netaddr = { .s_addr = cidr_to_netmask (val) };
    #ifdef INET_NETWORK_DEBUG
    {
    g_debug ("netaddr %s", inet_ntoa (netaddr));
    }
    #endif
                in->s_addr &= netaddr.s_addr;
                return 0;
    
            } else if (*p == 'x' || *p == 'X') {    /* skip number, e.g. 1.x.x.x */
                if (val > 0)
                    goto default_none;
    
            } else {
                goto default_none;
            }
            p++;
        }
    
        in->s_addr |= val << shift;
        return 0;
    
    default_none:
        ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_CONFIGURATION, "pgm_inet_network (\"%s\") failed.", s);
        in->s_addr = INADDR_NONE;
        return -1;
    }
    
    /* Converts a numbers-and-dots notation string into an IPv6 network number.
     *
     * ::1/128    => 0:0:0:0:0:0:0:1
     * ::1          => 0:0:0:0:0:0:0:1
     * ::1.2.3.4    => 0:0:0:0:1.2.3.4
     *
     * returns 0 on success, returns -1 on invalid address.
     */
    
    int
    inet6Network (
        const char*     __restrict__ s,        /* NULL terminated */
        struct in6_addr* __restrict__ in6
        )
    {
        const char    *p = s;
        char         s2[INET6_ADDRSTRLEN];
        char        *p2 = s2;
        unsigned     val = 0;
    
        if (!(NULL != s)) return -1;
        if (!(NULL != in6)) return -1;
    
        ZmqPGM_LOG_DEBUG ("pgm_inet6_network (s:\"%s\" in6:%p)",
             s, (const void*)in6);
    
    /* inet_pton cannot parse IPv6 addresses with subnet declarations, so
     * chop them off.
     *
     * as we are dealing with network addresses IPv6 zone indices are not important
     * so we can use the inet_xtoy functions.
     */
    /* first check for scope identifier and return failure */
        while (*p) {
            if (*p == '%') {
                ZmqPGM_LOG_DEBUG
                  ("pgm_inet_pton(AF_INET6) failed due to presence of scope identifier.");
                goto default_none;
            }
            p++;
        }
    
        p = s;
        while (*p) {
            if (*p == '/') break;
            *p2++ = *p++;
        }
        if (*p == 0) {
            if (inetPton (AF_INET6, s, in6)) return 0;
            ZmqPGM_LOG_DEBUG ("pgm_inet_pton(AF_INET6, \"%s\") failed.", s);
            goto default_none;
        }
    
        *p2 = 0;
        ZmqPGM_LOG_DEBUG ("net part %s", s2);
        if (!inetPton (AF_INET6, s2, in6)) {
            ZmqPGM_LOG_DEBUG ("pgm_inet_pton(AF_INET) failed parsing network part '%s'", s2);
            memcpy (in6, &in6addr_any, sizeof(in6addr_any));
            goto default_none;
        }
    
    #ifdef INET_NETWORK_DEBUG
        char sdebug[INET6_ADDRSTRLEN];
        ZmqPGM_LOG_DEBUG ("IPv6 network address: %s", inetNtop(AF_INET6, in6, sdebug,
          sizeof(sdebug)));
    #endif
    
        if (!scanPrefix(p + 1, 128, val)) {
            ZmqPGM_LOG_DEBUG("Invalid IPv6 prefix length.");
            goto default_none;
        }
        ZmqPGM_LOG_DEBUG ("subnet size %i", val);
    
    /* zero out host bits */
        for (int i = 128 - val, j = 15; i > 0; i -= 8, --j)
        {
            in6->s6_addr[ j ] &= i >= 8 ? 0x00 : (unsigned)(( 0xffU << i ) & 0xffU );
        }
    
        ZmqPGM_LOG_DEBUG ("effective IPv6 network address after subnet mask: %s",
            inetNtop(AF_INET6, in6, s2, sizeof(s2)));
        return 0;
    
    default_none:
        ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_CONFIGURATION, "pgm_inet6_network (\"%s\") failed.", s);
        memset (in6, 0xff, sizeof(*in6));    /* equivalent to IN6ADDR_NONE */
        return -1;
    }
    
    /* sockaddr_in6 version of pgm_inet6_network, we use sockaddr in order to
     * resolve and keep the scope identifier.
     */
    
    int
    sa6Network (
        const char*         __restrict__ s,        /* NULL terminated */
        struct sockaddr_in6* __restrict__ sa6
        )
    {
        const char    *p = s;
        char         s2[INET6_ADDRSTRLEN];
        char        *p2 = s2;
        unsigned     val = 0;
        struct addrinfo     hints = {
            .ai_flags    = AI_NUMERICHOST,
            .ai_family    = AF_INET6,
            .ai_socktype    = SOCK_STREAM,        /* not really */
            .ai_protocol    = IPPROTO_TCP,        /* not really */
        }, *result = NULL;
    
        if (!(NULL != s)) return -1;
        if (!(NULL != sa6)) return -1;
    
        ZmqPGM_LOG_DEBUG ("pgm_sa6_network (s:\"%s\" sa6:%p)",
             s, (const void*)sa6);
    
    /* getaddrinfo cannot parse IPv6 addresses with subnet declarations, so
     * chop them off.
     */
        p = s;
        while (*p) {
            if (*p == '/') break;
            *p2++ = *p++;
        }
        if (*p == 0) {
            if (0 == getaddrinfo (s, NULL, &hints, &result)) {
                memcpy (sa6, result->ai_addr, result->ai_addrlen);
                freeaddrinfo (result);
                return 0;
            }
            ZmqPGM_LOG_DEBUG ("getaddrinfo(AF_INET6, \"%s\") failed.", s);
            goto default_none;
        }
    
        *p2 = 0;
        ZmqPGM_LOG_DEBUG ("net part %s", s2);
        if (0 != getaddrinfo (s2, NULL, &hints, &result)) {
            ZmqPGM_LOG_DEBUG ("getaddrinfo(AF_INET) failed parsing network part '%s'", s2);
            goto default_none;
        }
    
        memcpy (sa6, result->ai_addr, result->ai_addrlen);
        freeaddrinfo (result);
    
    #ifdef INET_NETWORK_DEBUG
        char sdebug[INET6_ADDRSTRLEN];
        sockaddrNtop ((const struct sockaddr*)sa6, sdebug, sizeof(sdebug));
        ZmqPGM_LOG_DEBUG ("IPv6 network address: %s", sdebug);
    #endif
    
        if (!scanPrefix(p + 1, 128, val)) {
            ZmqPGM_LOG_DEBUG("Invalid IPv6 prefix length.");
            goto default_none;
        }
        ZmqPGM_LOG_DEBUG ("subnet size %i", val);
    
    /* zero out host bits */
        for (int i = 128 - val, j = 15; i > 0; i -= 8, --j)
        {
            sa6->sin6_addr.s6_addr[ j ] &= i >= 8 ? 0x00 : (unsigned)(( 0xffU <<
              i ) & 0xffU );
        }
    
    #ifdef INET_NETWORK_DEBUG
        sockaddrNtop ((const struct sockaddr*)sa6, sdebug, sizeof(sdebug));
        ZmqPGM_LOG_DEBUG ("effective IPv6 network address after subnet mask: %s", sdebug);
    #endif
        return 0;
    
    default_none:
        ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_CONFIGURATION, "pgm_sa6_network (\"%s\") failed.", s);
        memset (sa6, 0, sizeof(*sa6));
        sa6->sin6_family = AF_INET6;
        memset (&sa6->sin6_addr, 0xff, sizeof(struct in6_addr));
          /* equivalent to IN6ADDR_NONE */
        return -1;
    }
    
    /* create an internet address from network & host.
     *
     * expect compiler warnings on return type due to compatibility with inet_makeaddr.
     */
    
    struct in_addr
    inetMakeaddr (
        uint32_t    net,
    #    include <sys/socket.h>
    #endif
    #include "ZmqPGMFramework_.hh"
    #include "ZmqPGMInetLnaOf_.hh"
    
    namespace Zmq::PGMImpl {
    
    //#define INET_LNAOF_DEBUG
    
    /* Equivalent to the description of inet_lnaof(), extract the host
     * address out of an IP address.
     *     hostaddr = inet_lnaof(addr)
     *
     * nb: lnaof = local network address of
     *
     * returns TRUE if host address is defined, FALSE if only network address.
     */
    bool
    inetLnaof (
        struct in_addr* __restrict__    dst,    /* host byte order */
        const struct in_addr* __restrict__    src,
        const struct in_addr* __restrict__    netmask
        )
    {
        bool has_lna = false;
    
        ZmAssert(NULL != dst);
        ZmAssert(NULL != src);
        ZmAssert(NULL != netmask);
    
        dst->s_addr = src->s_addr & netmask->s_addr;
        has_lna = (0 != (src->s_addr & ~netmask->s_addr));
    
        return has_lna;
    }
    
    bool
    inet6Lnaof (
        struct in6_addr* __restrict__    dst,
        const struct in6_addr* __restrict__    src,
        const struct in6_addr* __restrict__    netmask
        )
    {
        bool has_lna = false;
    
        ZmAssert(NULL != dst);
        ZmAssert(NULL != src);
        ZmAssert(NULL != netmask);
    
        for (unsigned i = 0; i < 16; i++) {
            dst->s6_addr[i] = src->s6_addr[i] & netmask->s6_addr[i];
            has_lna |= (0 != (src->s6_addr[i] & !netmask->s6_addr[i]));
        }
    
        return has_lna;
    }
    
    /* eof */
    
    } // namespace Zmq::PGMImpl
    zmq_pgm/src/ZmqPGMIF.cc:#include "ZmqPGMInetLnaOf_.hh"
    zmq_pgm/src/ZmqPGMIF.cc:    if (AF_INET6 != family && 0 == inetNetwork (ifname, &in_addr))
    zmq_pgm/src/ZmqPGMIF.cc:    if (AF_INET != family && 0 == sa6Network (ifname, &sa6_addr))
    zmq_pgm/src/ZmqPGMIF.cc:            if (!inetLnaof (&lna, &in_addr, &netmask) &&
    zmq_pgm/src/ZmqPGMIF.cc:            if (!inet6Lnaof (&lna, &sa6_addr.sin6_addr, &netmask) &&
    zmq_pgm/src/ZmqPGMInetLnaOf_.hh:#ifndef ZmqPGMInetLnaOf__HH
    zmq_pgm/src/ZmqPGMInetLnaOf_.hh:#define ZmqPGMInetLnaOf__HH
    zmq_pgm/src/ZmqPGMInetLnaOf_.hh:bool inetLnaof (struct in_addr* __restrict__ dst, const struct in_addr* __restrict__ src,
    zmq_pgm/src/ZmqPGMInetLnaOf_.hh:bool inet6Lnaof (struct in6_addr* __restrict__ dst, const struct in6_addr* __restrict__ src,
    zmq_pgm/src/ZmqPGMInetLnaOf_.hh:#endif /* ZmqPGMInetLnaOf__HH */
    zmq_pgm/src/CMakeLists.txt:  ZmqPGMInetLnaOf.cc
    zmq_pgm/src/CMakeLists.txt:  ZmqPGMInetNetwork.cc
    zmq_pgm/src/ZmqPGMFramework_.hh:#include "ZmqPGMInetNetwork_.hh"
    zmq_pgm/src/ZmqPGMInetLnaOf.cc:#include "ZmqPGMInetLnaOf_.hh"
    zmq_pgm/src/ZmqPGMInetLnaOf.cc:inetLnaof (
    zmq_pgm/src/ZmqPGMInetLnaOf.cc:inet6Lnaof (
    zmq_pgm/src/ZmqPGMInetNetwork_.hh:#ifndef ZmqPGMInetNetwork__HH
    zmq_pgm/src/ZmqPGMInetNetwork_.hh:#define ZmqPGMInetNetwork__HH
    zmq_pgm/src/ZmqPGMInetNetwork_.hh: int inetNetwork (const char*__restrict__, struct in_addr*__restrict__);
    zmq_pgm/src/ZmqPGMInetNetwork_.hh: int inet6Network (const char*__restrict__, struct in6_addr*__restrict__);
    zmq_pgm/src/ZmqPGMInetNetwork_.hh: int sa6Network (const char*__restrict__, struct sockaddr_in6*__restrict__);
    zmq_pgm/src/ZmqPGMInetNetwork_.hh:#endif /* ZmqPGMInetNetwork__HH */
    zmq_pgm/src/ZmqPGMInetNetwork.cc:inetNetwork (
    zmq_pgm/src/ZmqPGMInetNetwork.cc:inet6Network (
    zmq_pgm/src/ZmqPGMInetNetwork.cc:sa6Network (
    zi/src/ZiResolver.cc:604:  if (ZiIP::parse(ip, text)) {
    zi/src/ZiIP.cc:122:bool ZiIP::parse(ZiIP &out, ZuCSpan host)
    [1/40] Building CXX object zi/src/CMakeFiles/Zi.dir/ZiIf.cc.o
    [2/40] Linking CXX shared library zi/src/libZi-0.1.0.so
    [3/40] Linking CXX shared library zmq/src/libZmq-0.1.0.so
    [4/40] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMError.cc.o
    [5/40] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMCPU.cc.o
    [6/40] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMEngine.cc.o
    [7/40] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMChecksum.cc.o
    ✓ • 0ms

## Activity

    $ rg -n -i 'cidr|prefixlen|subnet|netmask' zi/src z*/src/*IP*.hh z*/src/*Net*.hh | head -56; rg 'inetMakeaddr|inet6Makeaddr|inetNetof|inet6Netof' zmq_pgm/src; sed -n '308,364p;1400,1440p' zmq_pgm/src/ZmqPGMIF.cc; sed -n '357,433p' zi/src/ZiIP.hh; rg -n 'inAddr\(|in6Addr\(|operator ==' zi/src/ZiIP.hh; rg -n 'ZiIP|Network' docs/framework.md | head; tail -8 /tmp/pgm-index-removal.log; rg -n 'sockaddrCmp \(' zmq_pgm/src/ZmqPGMSockaddr.cc -A50 | head -55; rg -n 'ZiIP.*[mM]ask|[mM]ask.*ZiIP|class Z.*CIDR|struct Z.*CIDR' -g '*.hh' -g '!**/ext/**' | head -38
    zmq_pgm/src/ZmqPGMInetNetwork.cc:inetMakeaddr (
    zmq_pgm/src/ZmqPGMInetNetwork_.hh: struct in_addr inetMakeaddr (uint32_t, uint32_t);
    static inline
    bool
    is_in_net (
        const struct in_addr* __restrict__    addr,        /* host byte order */
        const struct in_addr* __restrict__    netaddr,
        const struct in_addr* __restrict__    netmask
        )
    {
        ZmAssert(NULL != addr);
        ZmAssert(NULL != netaddr);
        ZmAssert(NULL != netmask);
    
    #if defined(IF_DEBUG) && defined(ZmqPGM_DEBUG)
        const struct in_addr taddr    = { .s_addr = ZuBE<uint32_t> (addr->s_addr) };
        const struct in_addr tnetaddr = { .s_addr = ZuBE<uint32_t> (netaddr->s_addr) };
        const struct in_addr tnetmask = { .s_addr = ZuBE<uint32_t> (netmask->s_addr) };
        char saddr[INET_ADDRSTRLEN], snetaddr[INET_ADDRSTRLEN], snetmask[INET_ADDRSTRLEN];
        ZmqPGM_LOG_DEBUG ("is_in_net (addr:%s netaddr:%s netmask:%s)",
             inetNtop (AF_INET, &taddr,    saddr,    sizeof(saddr)),
             inetNtop (AF_INET, &tnetaddr, snetaddr, sizeof(snetaddr)),
             inetNtop (AF_INET, &tnetmask, snetmask, sizeof(snetmask)));
    #endif
    
        if ((addr->s_addr & netmask->s_addr) == (netaddr->s_addr & netmask->s_addr))
            return true;
        return false;
    }
    
    static
    bool
    is_in_net6 (
        const struct in6_addr* __restrict__    addr,
        const struct in6_addr* __restrict__    netaddr,
        const struct in6_addr* __restrict__    netmask
        )
    {
        ZmAssert(NULL != addr);
        ZmAssert(NULL != netaddr);
        ZmAssert(NULL != netmask);
    
    #if defined(IF_DEBUG) && defined(ZmqPGM_DEBUG)
        char saddr[INET6_ADDRSTRLEN], snetaddr[INET6_ADDRSTRLEN], snetmask[INET6_ADDRSTRLEN];
        ZmqPGM_LOG_DEBUG ("is_in_net6 (addr:%s netaddr:%s netmask:%s)",
             inetNtop (AF_INET6, addr, saddr, sizeof(saddr)),
             inetNtop (AF_INET6, netaddr, snetaddr, sizeof(snetaddr)),
             inetNtop (AF_INET6, netmask, snetmask, sizeof(snetmask)));
    #endif
    
        for (unsigned i = 0; i < 16; i++)
            if ((addr->s6_addr[i] & netmask->s6_addr[i]) != (netaddr->s6_addr[i] &
              netmask->s6_addr[i]))
                return false;
        return true;
    }
    
    /* parse interface entity into an interface-request structure.
     *
        }
    #endif
    
        send_list.push(group);
        ZmqPGM_LOG_DEBUG("parse_send_entity() evaluated as [%s].",
            static_cast<const char*>(describeGroups(send_list)));
        return true;
    }
    
    /* parse network parameter
     *
     * interface list; receive multicast group list; send multicast group
     */
    
    #define IS_HOSTNAME(x) (                 /* RFC 952 */ \
                    isalnum(x) || \
                    ((x) == '-') || \
                    ((x) == '.') \
                )
    #define IS_IP(x) ( \
                    isdigit(x) || \
                    ((x) == '.') || \
                    ((x) == '/') \
                )
    #define IS_IP6(x) ( \
                    isxdigit(x) || \
                    ((x) == ':') || \
                    ((x) == '/') || \
                    ((x) == '.') || \
                    ((x) == '[') || \
                    ((x) == ']') \
                )
    /* e.g. fe80::1%eth0.620    vlan tag,
     *      fe80::1%eth0:0      IP alias
     *      fe80::1%qe0_0       Solaris link name
     *
     * The Linux kernel generally doesn't care too much, but everything else falls apart with
     * random characters in interface names.  Hyphen is a popular problematic character.
     */
    #define IS_IP6_WITH_ZONE(x) ( \
                    IS_IP6(x) || \
          case V4:
        return m_addr.p<V4>().sin_family == AF_INET ?
          ZiIPType::V4 : ZiIPType::Null;
          case V6:
        return m_addr.p<V6>().sin6_family == AF_INET6 ?
          ZiIPType::V6 : ZiIPType::Null;
          default:
        return ZiIPType::Null;
        }
      }
    
      ZiIP ip() const {
        switch (type()) {
          case ZiIPType::V4:
        return ZiIP(m_addr.p<V4>().sin_addr);
          case ZiIPType::V6:
        return ZiIP(m_addr.p<V6>().sin6_addr);
          default:
        return ZiIP{};
        }
      }
      uint16_t port() const {
        switch (type()) {
          case ZiIPType::V4:
        return ntohs(m_addr.p<V4>().sin_port);
          case ZiIPType::V6:
        return ntohs(m_addr.p<V6>().sin6_port);
          default:
        return 0;
        }
      }
    
      const sockaddr_in &sin() const { return m_addr.p<V4>(); }
      sockaddr_in &sin() { return m_addr.p<V4>(); }
      const sockaddr_in6 &sin6() const { return m_addr.p<V6>(); }
      sockaddr_in6 &sin6() { return m_addr.p<V6>(); }
    
      struct sockaddr *sa() {
        switch (m_addr.type()) {
          case V4:
        return reinterpret_cast<struct sockaddr *>(
          static_cast<void *>(&m_addr));
          case V6:
        return reinterpret_cast<struct sockaddr *>(
          static_cast<void *>(&m_addr));
          default:
        return nullptr;
        }
      }
      const struct sockaddr *sa() const {
        return const_cast<ZiSockAddr *>(this)->sa();
      }
      int len() const {
        switch (m_addr.type()) {
          case V4:
        return sizeof(sockaddr_in);
          case V6:
        return sizeof(sockaddr_in6);
          default:
        return MaxLen;
        }
      }
    
      bool operator !() const { return type() == ZiIP::Null; }
      ZuOpBool
    
      friend inline bool operator ==(const ZiSockAddr &l, const ZiSockAddr &r) {
        return l.equals(r);
      }
      friend inline int operator <=>(const ZiSockAddr &l, const ZiSockAddr &r) {
        return l.cmp(r);
      }
    
      bool equals(const ZiSockAddr &a) const {
        return ip().equals(a.ip()) && port() == a.port();
      }
      int cmp(const ZiSockAddr &a) const {
    138:  const struct in_addr &inAddr() const { return m_addr.p<V4>(); }
    139:  struct in_addr &inAddr() { return m_addr.p<V4>(); }
    140:  const struct in6_addr &in6Addr() const { return m_addr.p<V6>(); }
    141:  struct in6_addr &in6Addr() { return m_addr.p<V6>(); }
    172:  friend inline bool operator ==(const ZiIP &l, const ZiIP &r) {
    340:    m_addr.p<V4>().sin_addr = ip.inAddr();
    347:    m_addr.p<V6>().sin6_addr = ip.in6Addr();
    423:  friend inline bool operator ==(const ZiSockAddr &l, const ZiSockAddr &r) {
    [9/40] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMGSI.cc.o
    [10/40] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMGaloisTables.cc.o
    [11/40] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMGetNodeAddr.cc.o
    [12/40] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMGetIfAddrs.cc.o
    [13/40] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMHistogram.cc.o
    [14/40] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMInetNetwork.cc.o
    [15/40] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMInetLnaOf.cc.o
    [16/40] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMIF.cc.o
    326:sockaddrCmp (
    327-    const struct sockaddr* __restrict__ sa1,
    328-    const struct sockaddr* __restrict__ sa2
    329-    )
    330-{
    331-    int retval = 0;
    332-
    333-    if (sa1->sa_family != sa2->sa_family)
    334-        retval = sa1->sa_family < sa2->sa_family ? -1 : 1;
    335-    else {
    336-        switch (sa1->sa_family) {
    337-        case AF_INET: {
    338-            struct sockaddr_in sa1_in, sa2_in;
    339-            memcpy (&sa1_in, sa1, sizeof(sa1_in));
    340-            memcpy (&sa2_in, sa2, sizeof(sa2_in));
    341-            if (sa1_in.sin_addr.s_addr != sa2_in.sin_addr.s_addr)
    342-                retval = sa1_in.sin_addr.s_addr < sa2_in.sin_addr.s_addr ? -1 : 1;
    343-            break;
    344-        }
    345-
    346-/* IN6_ARE_ADDR_EQUAL(a,b) only returns true or false, i.e. insufficient for sorting.
    347- */
    348-        case AF_INET6: {
    349-            struct sockaddr_in6 sa1_in6, sa2_in6;
    350-            memcpy (&sa1_in6, sa1, sizeof(sa1_in6));
    351-            memcpy (&sa2_in6, sa2, sizeof(sa2_in6));
    352-            retval = memcmp (&sa1_in6.sin6_addr, &sa2_in6.sin6_addr,
    353-              sizeof(struct in6_addr));
    354-            if (0 == retval && sa1_in6.sin6_scope_id != sa2_in6.sin6_scope_id)
    355-                retval = sa1_in6.sin6_scope_id < sa2_in6.sin6_scope_id ? -1 : 1;
    356-            break;
    357-        }
    358-
    359-        default:
    360-            break;
    361-        }
    362-    }
    363-    return retval;
    364-}
    365-
    366-/* Note that are sockaddr structure is not passed these functions inherently
    367- * cannot support IPv6 Zone Indices and hence are rather limited for the
    368- * link-local scope.
    369- */
    370-
    371-const char*
    372-inetNtop (
    373-    int             af,
    374-    const void* __restrict__ src,
    375-    char*        __restrict__ dst,
    376-    socklen_t         size
    ✓ • 0ms

## Activity

    $ rg -n 'Zu_nscan|Zu_atou|ZuTokenizer' zmq_pgm/src | head -26; rg 'prefix|[mM]ask\(|CIDR|[sS]ubnet' zu/src/Zu*.hh | grep -Ei 'Bit|IP|Mask' | head -30; sed -n '88,111p;1441,1481p' zmq_pgm/src/ZmqPGMIF.cc; rg 'class ZuTokenizer|struct Delimited' zu/src/ZuTokenizer.hh -A55 | head -60; tail -8 /tmp/pgm-index-removal.log; rg -n 'ZiIP|interfaceIP' zmq_pgm/src/ZmqPGMRx.cc -C3 | head -32; rg -n 'inet_lnaof|inet_network|Inet' zmq_pgm/PROVENANCE.md; rg 'ZmqPGMInet|ZmqPGMIndexTo' -g'!arc/**' -g'!**/ext/**' | head -24
    zmq_pgm/src/ZmqPGMIF.cc:40:#include <zof/ZuTokenizer.hh>
    zmq_pgm/src/ZmqPGMIF.cc:904:        auto field = ZuTokenizer::Delimited<','>::next(rest);
    zmq_pgm/src/ZmqPGMIF.cc:1497:        auto field = ZuTokenizer::Delimited<';'>::next(remaining);
    zmq_pgm/src/ZmqPGMInetNetwork.cc:39:    return Zu_nscan<>::atou(value, span.data(), span.length()) == span.length() &&
    zu/src/ZuBitfield.hh:  static constexpr uint64_t mask() { return 1; }
    zu/src/ZuBitfield.hh:  static constexpr uint64_t mask() { return 3; }
    zu/src/ZuBitfield.hh:  static constexpr uint64_t mask() { return 0xf; }
    zu/src/ZuBitfield.hh:  static constexpr uint64_t mask() { return 0xff; }
    zu/src/ZuBitfield.hh:  static constexpr uint64_t mask() { return 0xffff; }
    zu/src/ZuBitfield.hh:  static constexpr uint64_t mask() { return 0xffffffffULL; }
    zu/src/ZuBitfield.hh:  static constexpr uint64_t mask() { return ~uint64_t(0); }
    zu/src/ZuBitfield.hh:    return (w>>shift(i)) & mask();
    zu/src/ZuBitfield.hh:    return (w & ~(mask()<<s)) | (v<<s);
    zu/src/ZuUTF.hh:  static constexpr unsigned mask() { return ((1<<shift()) - 1); }
    zu/src/ZuUTF.hh:  unsigned inLen() const { return m_value & mask(); }
    zu/src/ZuUTF.hh:  unsigned outLen() const { return (m_value>>shift()) & mask(); }
    
    static inline bool is_in_net (const struct in_addr*__restrict__,
      const struct in_addr*__restrict__, const struct in_addr*__restrict__) ;
    static inline bool is_in_net6 (const struct in6_addr*__restrict__,
      const struct in6_addr*__restrict__, const struct in6_addr*__restrict__) ;
    static inline bool is_network_char (const int, const char) ;
    
    
    /* recommended address space for multicast:
     * rfc4607, rfc3180, rfc2365
     *
     * avoid 5 high-order bit overlap.
     *
     * loopback:  ffx1::/16
     * segment:   ffx2::/16
     * glop:      238/8
     * mysterious admin:  239/8,   ffx6::/16
     * site:      239.252-255/16,  ffx5::/16
     * org:       239.192/14,      ffx8::/16
     *
     * internets: 224.0.1.0-238.255.255.255,  ffxe::/16
     */
    
    static
                    ((x) == '%') || \
                    isalpha(x) || \
                    ((x) == '_') \
                    )
    #define IS_NETPARAM(x) ( \
                    ((x) == ',') || \
                    ((x) == ';') \
                )
    
    static inline
    bool
    is_network_char (
        const int        family,
        const char        c
        )
    {
        if (IS_HOSTNAME(c) ||
            (AF_INET == family && IS_IP(c)) ||
            ((AF_INET6 == family || AF_UNSPEC == family) && IS_IP6_WITH_ZONE(c)) ||
            IS_NETPARAM(c))
            return true;
        else
            return false;
    }
    
    static
    bool
    network_parse (
        const char*   __restrict__    network,        /* NULL terminated */
        int            family,            /* AF_UNSPEC | AF_INET | AF_INET6 */
        Groups&            recv_list,
        Groups&            send_list,
        Error** __restrict__    error
        )
    {
        enum { ENTITY_INTERFACE, ENTITY_RECEIVE, ENTITY_SEND, ENTITY_ERROR };
        int ec = ENTITY_INTERFACE;
        Interfaces source_list;
        Error* sub_error = NULL;
    
    /* pre-conditions */
    struct Delimited {
      // returns {} once input is exhausted
      inline static ZuCSpan next(ZuCSpan &span) {
        for (unsigned o = 0, n = span.length(); o < n; ++o)
          if (span[o] == Delimiter) {
        ZuCSpan token(&span[0], o);
        span.offset(o + 1);
        return token;
          }
        ZuCSpan token = span;
        span = {};
        return token;
      }
    };
    
    ZuInline constexpr bool isspace__(char c) {
      return ((c >= '\t' && c <= '\r') || c == ' ');
    }
    
    // - white-space delimited
    namespace WhiteSpace {
      // returns {} once input is exhausted
      inline ZuCSpan next(ZuCSpan &span) {
        for (unsigned o = 0, n = span.length(); o < n; ++o)
          if (isspace__(span[o])) {
        ZuCSpan token(&span[0], o);
        span.offset(o + 1);
        span.trim();
        return token;
          }
        ZuCSpan token = span;
        span = {};
        return token;
      }
    };
    
    }
    
    #endif /* ZuTokenizer_HH */
    [20/40] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMPacketParse.cc.o
    [21/40] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMPacketTest.cc.o
    [22/40] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMRateControl.cc.o
    [23/40] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMReedSolomon.cc.o
    [24/40] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMRecv.cc.o
    [25/40] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMSockaddr.cc.o
    [26/40] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMReceiver.cc.o
    [27/40] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMRx.cc.o
    124-  const auto &sendGroup = m_addr->sendGroups[0];
    125-  const auto &address = group.gsr_group;
    126-  const bool v6 = address.ss_family == AF_INET6;
    127:  ZiIP multicast = v6 ?
    128:    ZiIP{reinterpret_cast<const sockaddr_in6 &>(address).sin6_addr} :
    129:    ZiIP{reinterpret_cast<const sockaddr_in &>(address).sin_addr};
    130-  ZiCxnOptions options;
    131-  options.udp(m_udpPort != 0).multicast(true).loopBack(true).routerAlert(alert);
    132-  if (v6) {
    133-    options.mifIndex(sendGroup.gsr_interface);
    134-    if (!alert) options.mreq(ZiMReq{multicast, group.gsr_interface});
    135-  } else {
    136:    const auto interfaceIP = [](const sockaddr_storage &addr) {
    137:      return ZiIP{addr.ss_family == AF_INET ?
    138-    reinterpret_cast<const sockaddr_in &>(addr).sin_addr : in_addr{}};
    139-    };
    140:    options.mif(interfaceIP(sendGroup.gsr_addr));
    141:    if (!alert) options.mreq(ZiMReq{multicast, interfaceIP(group.gsr_addr)});
    142-  }
    143-
    144:  ZiIP local = v6 ? ZiIP{in6addr_any} : ZiIP{in_addr{}};
    145-  return ZmBlock<bool>{}([this, local, options, alert](auto done) {
    146-    m_datagramReady = ZuMv(done);
    147-    ZiConnectFn connect{[this, alert](const ZiCxnInfo &info) -> ZiConnection * {
    --
    170-  auto endpoint = static_cast<DatagramRx *>(m_datagrams[alert && !m_udpPort].ptr());
    171-  bool original = reinterpret_cast<const PGMImpl::Header *>(buf->data())->type ==
    172-    PGMImpl::PacketType::ODATA;
    173:  auto type = addr->sa_family == AF_INET6 ? ZiIPType::V6 : ZiIPType::V4;
    174-  ZiSockAddr dest;
    175-  dest.init(type);
    176-  memcpy(dest.sa(), addr, size);
    41:| `inet_lnaof.c` | `ZmqPGMInetLnaOf.cc` |
    45:| `inet_network.c` | `ZmqPGMInetNetwork.cc` |
    78:| `include/impl/inet_lnaof.h` | `ZmqPGMInetLnaOf_.hh` |
    79:| `include/impl/inet_network.h` | `ZmqPGMInetNetwork_.hh` |
    zmq_pgm/PROVENANCE.md:| `inet_lnaof.c` | `ZmqPGMInetLnaOf.cc` |
    zmq_pgm/PROVENANCE.md:| `inet_network.c` | `ZmqPGMInetNetwork.cc` |
    zmq_pgm/PROVENANCE.md:| `include/impl/inet_lnaof.h` | `ZmqPGMInetLnaOf_.hh` |
    zmq_pgm/PROVENANCE.md:| `include/impl/inet_network.h` | `ZmqPGMInetNetwork_.hh` |
    zmq_pgm/src/ZmqPGMInetLnaOf_.hh:#ifndef ZmqPGMInetLnaOf__HH
    zmq_pgm/src/ZmqPGMInetLnaOf_.hh:#define ZmqPGMInetLnaOf__HH
    zmq_pgm/src/ZmqPGMInetLnaOf_.hh:#endif /* ZmqPGMInetLnaOf__HH */
    zmq_pgm/src/ZmqPGMInetLnaOf.cc:#include "ZmqPGMInetLnaOf_.hh"
    zmq_pgm/src/CMakeLists.txt:  ZmqPGMInetLnaOf.cc
    zmq_pgm/src/CMakeLists.txt:  ZmqPGMInetNetwork.cc
    zmq_pgm/src/ZmqPGMFramework_.hh:#include "ZmqPGMInetNetwork_.hh"
    zmq_pgm/src/ZmqPGMInetNetwork_.hh:#ifndef ZmqPGMInetNetwork__HH
    zmq_pgm/src/ZmqPGMInetNetwork_.hh:#define ZmqPGMInetNetwork__HH
    zmq_pgm/src/ZmqPGMInetNetwork_.hh:#endif /* ZmqPGMInetNetwork__HH */
    zmq_pgm/src/ZmqPGMIF.cc:#include "ZmqPGMInetLnaOf_.hh"
    ✓ • 0ms

## Activity

    $ rg -ni 'cidr|prefixLength|subnetMask' --glob '*.hh' -g '!**/ext/**' | head -40; cat zmq_pgm/src/ZmqPGMInetNetwork.cc | head -25; sed -n '300,312p;817,842p' zmq_pgm/src/ZmqPGMIF.cc; tail -6 /tmp/pgm-index-removal.log; sed -n '111,129p' zi/src/ZiIP.cc; rg -n 'class Zu_nscan|struct Zu_nscan' zu/src | head; rg -n 'Zu_atou\(' zu/src/Zu_aton.hh | head; rg -n 'getAddrInfo|__restrict__|parse_interface' zmq_pgm/src/ZmqPGMIF.cc | head -26; rg -n 'ZuArray<char, IF_NAMESIZE|ZuStringN<IF_NAMESIZE|ZtString.*IF_NAMESIZE' | head -7
    zquic/src/Zquic.hh:106:enum { DefaultMigCIDRes = 1 };
    zquic/src/Zquic.hh:258:using Zquic_::CIDRoute;
    zquic/src/Zquic.hh:501:  HubParams &&migCIDRes(unsigned v) {
    zquic/src/Zquic.hh:502:    m_migCIDRes = clampMigCIDRes(v);
    zquic/src/Zquic.hh:561:  unsigned migCIDRes() const { return m_migCIDRes; }
    zquic/src/Zquic.hh:576:  static unsigned clampMigCIDRes(unsigned v) {
    zquic/src/Zquic.hh:609:  unsigned        m_migCIDRes = DefaultMigCIDRes;
    zquic/src/Zquic.hh:676:      m_migCIDRes = DefaultMigCIDRes;
    zquic/src/Zquic.hh:724:  unsigned migCIDRes() const { return m_migCIDRes; }
    zquic/src/Zquic.hh:799:      m_migCIDRes = params.migCIDRes();
    zquic/src/Zquic.hh:1046:  unsigned        m_migCIDRes = DefaultMigCIDRes;
    zquic/src/Zquic.hh:1474:  bool bindLocalCIDRoute(Cxn *cxn, Zquic_::LinkCID &cid) {
    zquic/src/Zquic.hh:1475:    return cxn->bindLocalCIDRoute_(m_routes, cid);
    zquic/src/ZquicCxn.hh:2556:      impl()->migrationCIDReady();
    zquic/src/ZquicCxn.hh:3664:  void migrationCIDReady() { }
    zquic/src/ZquicCxn.hh:4020:      reason = CIDReason::PeerRequest,
    zquic/src/ZquicCxn.hh:4035:    .reason = CIDReason::T(reason),
    zquic/src/ZquicCxn.hh:4076:    bool ordinary = app()->migrationMode() == MigrationMode::Active && app()->migCIDRes();
    zquic/src/ZquicCxn.hh:4081:    unsigned target = ordinary ? app()->migCIDRes() + 1 : 2;
    zquic/src/ZquicCxn.hh:4116:    bool selected = selectPeerCIDRx(
    zquic/src/ZquicCxn.hh:4125:  bool selectPeerCIDRx(
    zquic/src/ZquicCxn.hh:4174:    reason = CIDReason::PathPromoted,
    zquic/src/ZquicCxn.hh:4191:      .reason = CIDReason::T(reason),
    zquic/src/ZquicCxn.hh:4249:  bool bindLocalCIDRoutes_(Routes &routes) {
    zquic/src/ZquicCxn.hh:4252:      if (!bindLocalCIDRoute_(routes, cid)) return false;
    zquic/src/ZquicCxn.hh:4256:  bool bindLocalCIDRoute_(Routes &routes, LinkCID &cid) {
    zquic/src/ZquicCxn.hh:4261:    reason = CIDReason::RouteInstall,
    zquic/src/ZquicCxn.hh:4276:      .reason = CIDReason::T(reason),
    zquic/src/ZquicCxn.hh:4287:  void retireLocalCIDRoutes_(Routes &routes) {
    zquic/src/ZquicCxn.hh:4295:    reason = CIDReason::RouteRetire,
    zquic/src/ZquicCxn.hh:4310:      .reason = CIDReason::T(reason),
    zquic/src/ZquicCxn.hh:4321:  void tombstoneLocalCIDRoutes_(Routes &routes) {
    zquic/src/ZquicCxn.hh:4329:    reason = CIDReason::RouteTombstone,
    zquic/src/ZquicCxn.hh:4344:      .reason = CIDReason::T(reason),
    zquic/src/ZquicCxn.hh:4410:    reason = CIDReason::Sequence,
    zquic/src/ZquicCxn.hh:4425:      .reason = CIDReason::T(reason),
    zquic/src/ZquicCxn.hh:4445:    reason = CIDReason::ID,
    zquic/src/ZquicCxn.hh:4460:      .reason = CIDReason::T(reason),
    zquic/src/ZquicCxn.hh:4490:      reason = resetToken.valid() ? CIDReason::ResetToken : CIDReason::None,
    zquic/src/ZquicCxn.hh:4505:        .reason = CIDReason::T(reason),
    /* vim:ts=8:sts=8:sw=4:noai:noexpandtab
     *
     * portable implementations of inet_network and inet_network6.
     *
     * Copyright (c) 2006-2011 Miru Limited.
     *
     * This library is free software; you can redistribute it and/or
     * modify it under the terms of the GNU Lesser General Public
     * License as published by the Free Software Foundation; either
     * version 2.1 of the License, or (at your option) any later version.
     *
     * This library is distributed in the hope that it will be useful,
     * but WITHOUT ANY WARRANTY; without even the implied warranty of
     * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
     * Lesser General Public License for more details.
     *
     * You should have received a copy of the GNU Lesser General Public
     * License along with this library; if not, write to the Free Software
     * Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
     */
    
    #include <ctype.h>
    #include <zof/Zu_aton.hh>
    
    #include "ZmqPGMFramework_.hh"
            freeAddrInfo (res);
        }
        else
            ZmqPGM_WARN (ZmqPGM_TR(
              "Failed to discover default network parameters, verify hostname "
              "configuration."));
    }
    
    static inline
    bool
    is_in_net (
        const struct in_addr* __restrict__    addr,        /* host byte order */
        const struct in_addr* __restrict__    netaddr,
        }
    #endif
        freeifaddrs (ifap);
        return true;
    }
    
    /* Parse a multicast address or resolve a DNS name through Zi.
     *
     * Zone indices are ignored as interface specification is already available.
     *
     * reserved addresses may flag warnings:
     *
     * 224.0.0.0/24 for local network control
     * 224.0.1/24 for internetwork control
     * 169.254.255.255, ff02::1 all local nodes on segment
     * ff02::2 all routers
     * ff05::1 all nodes
     * ff0x::fb multicast DNS
     * ff0x::108 NIS
     * ff05::1:3 DHCP
     *
     * returns TRUE on success, FALSE on error and sets error appropriately.
     */
    
    static
    bool
    [28/40] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMRxWindow.cc.o
    [29/40] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMSocket.cc.o
    [30/40] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMTimer.cc.o
    [31/40] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMTSI.cc.o
    [32/40] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMTx.cc.o
    [33/40] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMSource.cc.o
      if (compressed < 0) return group == 8;
      unsigned missing = 8 - group;
      if (!missing) return false;
      unsigned tail = group - unsigned(compressed);
      memmove(
        &addr.s6_addr[(unsigned(compressed) + missing) << 1],
        &addr.s6_addr[unsigned(compressed) << 1], tail << 1);
      memset(&addr.s6_addr[unsigned(compressed) << 1], 0, missing << 1);
      return true;
    }
    
    bool ZiIP::parse(ZiIP &out, ZuCSpan host)
    {
      in_addr v4;
      if (pton4(host, v4)) {
        out = v4;
        return true;
      }
      in6_addr v6;
    zu/src/Zu_aton.hh:170:template <class Fmt> struct Zu_nscan_ {
    zu/src/Zu_aton.hh:297:struct Zu_nscan : public Zu_nscan_<Fmt> {
    zu/src/Zu_aton.hh:329:template <class Fmt> struct Zu_nscan<Fmt, -1> : public Zu_nscan_<Fmt> { };
    332:ZuInline unsigned Zu_atou(T &v, const char *buf, unsigned n) {
    89:static inline bool is_in_net (const struct in_addr*__restrict__,
    90:  const struct in_addr*__restrict__, const struct in_addr*__restrict__) ;
    91:static inline bool is_in_net6 (const struct in6_addr*__restrict__,
    92:  const struct in6_addr*__restrict__, const struct in6_addr*__restrict__) ;
    275:    if (getAddrInfo ("", NULL, &res, NULL))
    311:    const struct in_addr* __restrict__    addr,        /* host byte order */
    312:    const struct in_addr* __restrict__    netaddr,
    313:    const struct in_addr* __restrict__    netmask
    339:    const struct in6_addr* __restrict__    addr,
    340:    const struct in6_addr* __restrict__    netaddr,
    341:    const struct in6_addr* __restrict__    netmask
    383:parse_interface (
    386:    const char*          __restrict__    ifname,            /* NULL terminated */
    387:    struct InterfaceSpec* __restrict__    ir,
    389:    Error**          __restrict__    error
    407:    ZmqPGM_LOG_DEBUG ("parse_interface (family:%s ifname:%s%s%s ir:%p error:%p)",
    450:                ZmqPGM_LOG_DEBUG ("parse_interface() failed: %s",
    478:                ZmqPGM_LOG_DEBUG ("parse_interface() failed: %s",
    517:                    ZmqPGM_LOG_DEBUG ("parse_interface() failed: %s",
    534:                    ZmqPGM_LOG_DEBUG ("parse_interface() failed: %s",
    558:                ZmqPGM_LOG_DEBUG ("parse_interface() failed: %s",
    586:            ZmqPGM_LOG_DEBUG ("parse_interface() failed: %s",
    646:                  ("parse_interface (\"%s\") evaluated as { %s "
    704:                        ZmqPGM_LOG_DEBUG ("parse_interface() failed: %s",
    764:                        ZmqPGM_LOG_DEBUG ("parse_interface() failed: %s",
    807:            ZmqPGM_LOG_DEBUG ("parse_interface() failed: %s",
    ✓ • 0ms

## Activity

    $ python3 - <<'PY'
        from pathlib import Path
        import re
        src=Path('zmq_pgm/src')
        def change(name,a,b,replacement):
         p=src/name
         s=p.read_text()
         i=s.index(a); j=s.index(b,i)
         p.write_text(s[:i]+replacement+s[j:])
        for name in ['CMakeLists.txt','ZmqPGMFramework_.hh','../PROVENANCE.md']:
         p=src/name
         p.write_text(''.join(line for line in p.read_text().splitlines(True) if 'ZmqPGMIndexTo' not in line))
        for n in ['Addr','Name']:
         for ext in ['.cc','_.hh']:
          (src/('ZmqPGMIndexTo'+n+ext)).unlink()
        change('ZmqPGMSocket.hh','struct InterfaceReq {','ZtEnumNS(', '')
        change('ZmqPGMSocket_.hh','\tbool bind_interfaces(', '\tbool connect_group(','''\tbool bindInterfaces(const SockAddr &address, const sockaddr_storage &source, Error **error);
        ''')
        change('ZmqPGM.cc','  PGMImpl::InterfaceReq iface{};', '      !socket->configureGroups', '''  if (!addr.sa_addr.gsi.create_from_hostname(nullptr) ||
              !socket->bindInterfaces(addr, group.gsr_addr, nullptr) ||
        ''')
        change('ZmqPGMSocket.cc','bool\nSocket::bind_interfaces(', '\tif (lock.trylock())', '''bool Socket::bindInterfaces(
          const SockAddr &address, const sockaddr_storage &source, Error **error)
        {
          if (source.ss_family != family) return false;
          if (address.sa_addr.sport && address.sa_addr.sport == address.sa_port) return false;
        
        ''')
        change('ZmqPGMSocket.cc','\tZmqPGM_LOG_DEBUG\n\t  ("bind3 ', '\tif (!tsi.sport)', '''\ttsi = address.sa_addr;
        \tdport = address.sa_port;
        ''')
        change('ZmqPGMSocket.cc','\tif (send_req->ir_address.ss_family', '\tauto addr = reinterpret_cast<struct sockaddr*>(&send_addr);', '''\tsend_addr = source;
        ''')
        change('ZmqPGMIF.cc','\t\t\t} else {\n/* one of many addresses, leave address undetermined. */', '\t\t\tcontinue;', '''\t\t\t\tif (family != AF_UNSPEC) break;
        \t\t\t} else {
        \t\t\t\t// Defer selection until the multicast group determines the family.
        \t\t\t\tir->ir_addr = {};
        \t\t\t}
        ''')
        p=src/'ZmqPGMIF.cc'
        s=p.read_text().replace('struct InterfaceSpec resolved_interface;', 'InterfaceSpec resolved_interface{};')
        p.write_text(s)
        PY
        rg 'bind_interfaces|InterfaceReq|ZmqPGMIndexTo|ifIndexto|send_req|recv_req|sockaddrlen' zmq_pgm/src zmq_pgm/PROVENANCE.md; git diff --check
        export ZPROVE_JS="$PWD/deps/pnpm/zverify/pnpm-274853ba902d433fd557/node_modules/zprove/bin/zprove.js"; cmake --build build/mq --target zmq_pgm-unit-tests -j6 > /tmp/pgm-index-removal.log 2>&1; status=$?; tail -18 /tmp/pgm-index-removal.log; exit $status
    [22/40] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMRateControl.cc.o
    [23/40] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMReedSolomon.cc.o
    [24/40] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMRecv.cc.o
    [25/40] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMSockaddr.cc.o
    [26/40] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMReceiver.cc.o
    [27/40] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMRx.cc.o
    [28/40] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMRxWindow.cc.o
    [29/40] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMSocket.cc.o
    [30/40] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMTimer.cc.o
    [31/40] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMTSI.cc.o
    [32/40] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMTx.cc.o
    [33/40] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMSource.cc.o
    [34/40] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMTxWindow.cc.o
    [35/40] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMWsaError.cc.o
    [36/40] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMVersion.cc.o
    [37/40] Linking CXX shared module zmq_pgm/src/libZmqPGM.so
    [38/40] Building CXX object zmq_pgm/test/CMakeFiles/ZmqPGMTest.dir/ZmqPGMTest.cc.o
    [39/40] Linking CXX executable bin/ZmqPGMTest
    ✓ • 37.80s

## Activity

    $ rg -n 'ZuArray<char|ZtString|ZuStringN' zmq_pgm/src/ZmqPGMIF.cc | head -14; sed -n '145,186p' zi/src/ZiIP.hh; sed -n '220,254p' zmq_pgm/src/ZmqPGMSockaddr.cc; tail -6 /tmp/pgm-index-removal.log; sed -n '1450,1507p' zmq_pgm/src/ZmqPGMIF.cc; rg 'ZuArray<char, [1-9].*>' zi/src | head -12; rg -n 'ZuCSpan\b|\bdata\(' zi/src/ZiIP.hh | head
    42:#include <zof/ZtString.hh>
    925:        ZtString<> token = field;
    990:        ZtString<> token = field;
    1011:        ZtString<> token = field;
    1033:    ZtString<ZtStringHeapID<"Zmq.PGM.GroupText">> result;
    1504:        ZtString<> token = field;
    
      bool equals(const ZiIP &a) const {
        if (m_addr.type() != a.m_addr.type()) return false;
        switch (m_addr.type()) {
          case V4:
        return m_addr.p<V4>().s_addr == a.m_addr.p<V4>().s_addr;
          case V6:
        return !memcmp(
          m_addr.p<V6>().s6_addr, a.m_addr.p<V6>().s6_addr,
          sizeof(in6_addr));
          default:
        return true;
        }
      }
      int cmp(const ZiIP &a) const {
        if (int i = ZuCompare(m_addr.type(), a.m_addr.type())) return i;
        switch (m_addr.type()) {
          case V4:
        return ZuCompare(m_addr.p<V4>().s_addr, a.m_addr.p<V4>().s_addr);
          case V6:
        return memcmp(
          m_addr.p<V6>().s6_addr, a.m_addr.p<V6>().s6_addr,
          sizeof(in6_addr));
          default:
        return 0;
        }
      }
      friend inline bool operator ==(const ZiIP &l, const ZiIP &r) {
        return l.equals(r);
      }
      friend inline int operator <=>(const ZiIP &l, const ZiIP &r) {
        return l.cmp(r);
      }
    
      uint32_t hash() const {
        switch (m_addr.type()) {
          case V4:
        return
          ZuHash<uint8_t>::hash(V4) ^
          ZuHash<uint32_t>::hash(m_addr.p<V4>().s_addr);
          case V6:
        return
            memcpy (&s6, sa, sizeof(s6));
            scope_id = s6.sin6_scope_id;
        } else
            scope_id = 0;
        return scope_id;
    }
    
    int
    sockaddrNtop (
        const struct sockaddr* __restrict__ sa,
        char*               __restrict__    host,
        size_t                    hostlen
        )
    {
        return getnameinfo (sa, sockaddrLen (sa),
                    host, hostlen,
                    NULL, 0,
                    NI_NUMERICHOST);
    }
    
    int
    sockaddrPton (
        const char*     __restrict__ src,
        struct sockaddr* __restrict__ dst        /* will error on wrong size */
        )
    {
        struct addrinfo hints = {
            .ai_flags    = AI_NUMERICHOST,
            .ai_family    = AF_UNSPEC,
            .ai_socktype    = SOCK_STREAM,        /* not really */
            .ai_protocol    = IPPROTO_TCP,        /* not really */
        }, *result = NULL;
        const int status = getaddrinfo (src, NULL, &hints, &result);
        if (ZuLikely(0 == status)) {
            memcpy (dst, result->ai_addr, result->ai_addrlen);
    [34/40] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMTxWindow.cc.o
    [35/40] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMWsaError.cc.o
    [36/40] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMVersion.cc.o
    [37/40] Linking CXX shared module zmq_pgm/src/libZmqPGM.so
    [38/40] Building CXX object zmq_pgm/test/CMakeFiles/ZmqPGMTest.dir/ZmqPGMTest.cc.o
    [39/40] Linking CXX executable bin/ZmqPGMTest
    static inline
    bool
    is_network_char (
        const int        family,
        const char        c
        )
    {
        if (IS_HOSTNAME(c) ||
            (AF_INET == family && IS_IP(c)) ||
            ((AF_INET6 == family || AF_UNSPEC == family) && IS_IP6_WITH_ZONE(c)) ||
            IS_NETPARAM(c))
            return true;
        else
            return false;
    }
    
    static
    bool
    network_parse (
        const char*   __restrict__    network,        /* NULL terminated */
        int            family,            /* AF_UNSPEC | AF_INET | AF_INET6 */
        Groups&            recv_list,
        Groups&            send_list,
        Error** __restrict__    error
        )
    {
        enum { ENTITY_INTERFACE, ENTITY_RECEIVE, ENTITY_SEND, ENTITY_ERROR };
        int ec = ENTITY_INTERFACE;
        Interfaces source_list;
        Error* sub_error = NULL;
    
    /* pre-conditions */
        ZmAssert(NULL != network);
        ZmAssert(AF_UNSPEC == family || AF_INET == family || AF_INET6 == family);
    
    
    
        ZmqPGM_LOG_DEBUG
          ("network_parse (network:%s%s%s family:%s recv_list:%p send_list:%p error:%p)",
            network ? "\"" : "", network ? network : "(null)", network ? "\"" : "",
            familyString (family),
            (const void*) &recv_list,
            (const void*) &send_list,
            (const void*)error);
    
        ZuCSpan remaining{network, strlen(network)};
        while (remaining) {
            auto field = ZuTokenizer::Delimited<';'>::next(remaining);
            for (unsigned char byte : field) {
                if (is_network_char(family, byte)) continue;
                setError(error, ZmqPGM_ERROR_DOMAIN_IF, ZmqPGM_ERROR_INVAL,
                    ZmqPGM_TR("'%c' is not a valid character."), byte);
                goto free_lists;
            }
            ZtString<> token = field;
            const char* entity = field ? static_cast<const char*>(token) : nullptr;
            switch (ec++) {
            case ENTITY_INTERFACE:
    264:  static bool parse(ZiIP &, ZuCSpan);
    ✓ • 0ms

## Assistant

The index helpers are gone, and the socket now takes the address selected by the parser. `ZiIP` covers numeric addresses and DNS. I’ll keep CIDR and IPv6 zone handling in the PGM parser using Z’s tokenizer, number parser, and `ZiIf`.

## Activity

    $ rg -n 'parse_interface\b|is_in_net|ZmqPGMInet|IF_DEBUG|parse_group' zmq_pgm/src/ZmqPGMIF.cc | tail -28; head -55 zmq_pgm/src/ZmqPGMIF.cc; rg -n 'ZuArray<char, [1-9]' zmq_pgm/src | head; ls /sys/class/net; rg 'ZiIP::parse\(' -g '*.cc' | head -9; rg -n 'nscan|Zu_atou' zu/src/Zu_aton.hh | tail -10; rg -n 'ZuArray.hh' zmq_pgm/src/ZmqPGMIF.cc; git status --short | tail -16
    348:#if defined(IF_DEBUG) && defined(ZmqPGM_DEBUG)
    350:    ZmqPGM_LOG_DEBUG ("is_in_net6 (addr:%s netaddr:%s netmask:%s)",
    383:parse_interface (
    407:    ZmqPGM_LOG_DEBUG ("parse_interface (family:%s ifname:%s%s%s ir:%p error:%p)",
    437:#ifdef IF_DEBUG
    450:                ZmqPGM_LOG_DEBUG ("parse_interface() failed: %s",
    478:                ZmqPGM_LOG_DEBUG ("parse_interface() failed: %s",
    517:                    ZmqPGM_LOG_DEBUG ("parse_interface() failed: %s",
    534:                    ZmqPGM_LOG_DEBUG ("parse_interface() failed: %s",
    558:                ZmqPGM_LOG_DEBUG ("parse_interface() failed: %s",
    586:            ZmqPGM_LOG_DEBUG ("parse_interface() failed: %s",
    642:#ifdef IF_DEBUG
    646:                  ("parse_interface (\"%s\") evaluated as { %s "
    669:                is_in_net (&ifaddr, &in_addr, &netmask))
    704:                        ZmqPGM_LOG_DEBUG ("parse_interface() failed: %s",
    728:                is_in_net6 (&ifaddr, &sa6_addr.sin6_addr, &netmask))
    764:                        ZmqPGM_LOG_DEBUG ("parse_interface() failed: %s",
    807:            ZmqPGM_LOG_DEBUG ("parse_interface() failed: %s",
    812:#ifdef IF_DEBUG
    815:        ZmqPGM_LOG_DEBUG ("parse_interface (\"%s\") evaluted as { %s }.",
    843:parse_group (
    856:    ZmqPGM_LOG_DEBUG ("parse_group (family:%s group:%s%s%s addr:%p error:%p)",
    928:        if (!parse_interface(family, token, &ir, &parseError)) {
    991:        if (parse_group (AF_UNSPEC, token, (struct sockaddr*)&ss,
    1014:        if (!parse_group(family, token, address, error)) return false;
    1143:        if (!parse_interface (address_family, ir->ir_name, &resolved_interface, error))
    1348:    if (!parse_group (family, entity, (struct sockaddr*)&send_gsr->gsr_group, error))
    1366:            if (!parse_interface (send_gsr->gsr_group.ss_family,
    /* vim:ts=8:sts=8:sw=4:noai:noexpandtab
     *
     * network interface handling.
     *
     * Copyright (c) 2006-2012 Miru Limited.
     *
     * This library is free software; you can redistribute it and/or
     * modify it under the terms of the GNU Lesser General Public
     * License as published by the Free Software Foundation; either
     * version 2.1 of the License, or (at your option) any later version.
     *
     * This library is distributed in the hope that it will be useful,
     * but WITHOUT ANY WARRANTY; without even the implied warranty of
     * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
     * Lesser General Public License for more details.
     *
     * You should have received a copy of the GNU Lesser General Public
     * License along with this library; if not, write to the Free Software
     * Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
     */
    
    #ifndef _GNU_SOURCE
    #    define _GNU_SOURCE
    #endif
    
    #include <errno.h>
    #include <ctype.h>
    #include <stdio.h>
    #ifndef _WIN32
    #ifdef _AIX
    #       define IP_MULTICAST
    #endif
    #    include <arpa/inet.h>
    #    include <sys/types.h>
    #    include <sys/socket.h>
    #    include <netdb.h>        /* _GNU_SOURCE for EAI_NODATA */
    #endif
    #include <zof/ZiIf.hh>
    #include <zof/ZiIP.hh>
    #include <zof/ZuTokenizer.hh>
    #include <zof/ZtArray.hh>
    #include <zof/ZtString.hh>
    
    #include "ZmqPGMI18n_.hh"
    #include "ZmqPGMFramework_.hh"
    #include "ZmqPGMInetLnaOf_.hh"
    #include "ZmqPGMIF.hh"
    
    namespace Zmq::PGMImpl {
    
    #define IF_DEBUG
    
    /* temporary structure to contain interface name whilst address family
     * has not been resolved.
     */
    docker0
    enp39s0
    lo
    tailscale0
    zmq_pgm/src/ZmqPGMIF.cc:    ZiIP::parse(ip, ZuCSpan{text.data() + 1, text.length() - 2});
    zhttp/util/zhttp.cc:    if (!ZiIP::parse(ip, authority.host)) return false;
    zhttp/src/ZhttpURL.cc:    if (!ZiIP::parse(ip, parsed.host) || !ip.v6())
    zhttp/src/ZhttpClient.cc:    if (!ZiIP::parse(ip, parsed.host) || !ip.v6()) {
    zum/src/zumd_oauth.cc:  return ZiIP::parse(lip, ZuCSpan{l.host}) &&
    zum/src/zumd_oauth.cc:    ZiIP::parse(rip, ZuCSpan{r.host}) && lip.loopback() && lip == rip;
    zi/test/ZiIPTest.cc:    ZuCheckRT(ZiIP::parse(ip, value), log_(value));
    zi/test/ZiIPTest.cc:    ZuCheckRT(!ZiIP::parse(ip, value), log_(value));
    zi/test/ZiIPTest.cc:  ZuCheckRT(ZiIP::parse(ip, ZuCSpan{framed + 1, sizeof(framed) - 3}),
    297:struct Zu_nscan : public Zu_nscan_<Fmt> {
    298:  using Len = Zu_nscan_<Fmt>::Len;
    310:    return Zu_nscan_<Fmt>::atou_(v, buf + o, n - o) + o;
    318:    return Zu_nscan_<Fmt>::atoi_(v, buf + o, n - o) + o;
    326:    return Zu_nscan_<Fmt>::atof_(v, buf + o, n - o) + o;
    329:template <class Fmt> struct Zu_nscan<Fmt, -1> : public Zu_nscan_<Fmt> { };
    332:ZuInline unsigned Zu_atou(T &v, const char *buf, unsigned n) {
    333:  return Zu_nscan<>::atou(v, buf, n);
    337:  return Zu_nscan<>::atoi(v, buf, n);
    341:  return Zu_nscan<>::atof(v, buf, n);
     M zmq_pgm/src/ZmqPGMTxWindow.cc
     M zmq_pgm/src/ZmqPGMTxWindow_.hh
     M zmq_pgm/src/ZmqPGMVersion.cc
     M zmq_pgm/src/ZmqPGMWsaError.cc
     M zpkt/itest/zpktdkfixture.cc
     M zpkt/itest/zpktdkpackettest.cc
     M zpkt/itest/zpktlooptest.cc
     M zpkt/itest/zpktmlx_test.cc
     M zpkt/itest/zpktsf_test.cc
     M zpkt/src/ZpktIngress.cc
     M zpkt/src/ZpktNif.cc
    ?? arc/zmq/009_pgm_build_config/
    ?? arc/zmq/010_pgm_interface_lookup/
    ?? zi/src/ZiIf.cc
    ?? zi/src/ZiIf.hh
    ?? zmq_pgm/src/ZmqPGMPacketState.hh
    ✓ • 0ms

## Activity

    $ python3 - <<'PY'
        from pathlib import Path
        src=Path('zmq_pgm/src')
        for name in ['CMakeLists.txt','ZmqPGMFramework_.hh','../PROVENANCE.md']:
         p=src/name
         p.write_text(''.join(line for line in p.read_text().splitlines(True) if 'ZmqPGMInet' not in line))
        for n in ['LnaOf','Network']:
         for ext in ['.cc','_.hh']:
          (src/('ZmqPGMInet'+n+ext)).unlink()
        p=src/'ZmqPGMIF.cc'
        s=p.read_text().replace('#include "ZmqPGMInetLnaOf_.hh"\n','')
        s=s.replace('#include <zof/ZiIf.hh>\n#include <zof/ZiIP.hh>', '''#include <zof/ZuArray.hh>
        #include <zof/Zu_aton.hh>''').replace('#include <zof/ZtString.hh>', '''#include <zof/ZtString.hh>
        #include <zof/ZiIf.hh>
        #include <zof/ZiIP.hh>''')
        s=s[:s.index('static inline bool is_in_net')]+s[s.index('static inline bool is_network_char'):]
        s=s[:s.index('static inline\nbool\nis_in_net (')]+'''// PGM accepts abbreviated IPv4 networks such as 10.1 and 10.1.x.x.
        static bool parseNetworkIP(ZiIP &ip, ZuCSpan text)
        {
          if (ZiIP::parse(ip, text)) return true;
          if (!text || text.length() > 15) return false;
          ZuArray<char, 16> address;
          for (unsigned i = 0; i < 4; ++i) {
            if (i) address << '.';
            if (!text) {
              address << '0';
              continue;
            }
            auto part = ZuTokenizer::Delimited<'.'>::next(text);
            if (!part || part.length() > 3) return false;
            if (part == "x" || part == "X") address << '0';
            else address << part;
          }
          return !text && ZiIP::parse(ip, address);
        }
        
        // An explicit prefix selects a subnet. A bare network address uses the
        // interface's own mask, and a bare host address must match exactly.
        static bool matchesNetwork(const ZiIP &ip, const ifaddrs &iface, unsigned prefix)
        {
          auto bytes = [](const sockaddr *addr) -> const uint8_t * {
            if (addr->sa_family == AF_INET)
              return reinterpret_cast<const uint8_t *>(
                &reinterpret_cast<const sockaddr_in *>(addr)->sin_addr);
            return reinterpret_cast<const sockaddr_in6 *>(addr)->sin6_addr.s6_addr;
          };
          if (!prefix && !iface.ifa_netmask) return false;
          auto local = bytes(iface.ifa_addr);
          auto mask = prefix ? nullptr : bytes(iface.ifa_netmask);
          auto network = ip.v4() ?
            reinterpret_cast<const uint8_t *>(&ip.inAddr()) : ip.in6Addr().s6_addr;
          for (unsigned i = 0, n = ip.v4() ? 4 : 16; i < n; ++i) {
            if (mask) {
              if ((local[i] & mask[i]) != network[i]) return false;
            } else {
              if (!prefix) break;
              unsigned bits = prefix < 8 ? prefix : 8;
              if ((local[i] ^ network[i]) >> (8 - bits)) return false;
              prefix -= bits;
            }
          }
          return true;
        }
        
        static bool parse_interface(
          int family, const char *name, InterfaceSpec *ir, Error **error)
        {
          auto invalid = [name, error]() {
            setError(error, ZmqPGM_ERROR_DOMAIN_IF, ZmqPGM_ERROR_NODEV,
              ZmqPGM_TR("Invalid interface or network %s"), name);
            return false;
          };
          unsigned index = ZiIf::nameToIndex(name);
          unsigned scope = 0, prefix = 0;
          ZiIP ip;
          if (!index) {
            ZuCSpan text{name, strlen(name)};
            bool bracketed = text.length() > 2 && text[0] == '[' && text[text.length() - 1] == ']';
            if (bracketed) text = ZuCSpan{text.data() + 1, text.length() - 2};
            auto length = text.length();
            auto host = ZuTokenizer::Delimited<'/'>::next(text);
            bool cidr = host.length() != length;
            length = host.length();
            auto literal = ZuTokenizer::Delimited<'%'>::next(host);
            bool scoped = literal.length() != length;
            if (!parseNetworkIP(ip, literal)) {
              if (cidr || scoped || bracketed || !literal || ip.resolve(literal) != Zi::OK)
                return invalid();
            }
            if (ip.multicast()) {
              setError(error, ZmqPGM_ERROR_DOMAIN_IF, ZmqPGM_ERROR_XDEV,
                ZmqPGM_TR("Expected an interface, found multicast group %s"), name);
              return false;
            }
            if ((bracketed || scoped) && !ip.v6()) return invalid();
            if (cidr && (!text || text.length() > 3 ||
                Zu_atou(prefix, text.data(), text.length()) != text.length() ||
                !prefix || prefix > (ip.v4() ? 32U : 128U))) return invalid();
            if (scoped) {
              if (!host || host.length() >= IF_NAMESIZE) return invalid();
              if (Zu_atou(scope, host.data(), host.length()) != host.length()) {
                ZuArray<char, IF_NAMESIZE> zone{host};
                scope = ZiIf::nameToIndex(zone.c_str());
              }
              if (!scope) return invalid();
            }
            int af = ip.v4() ? AF_INET : AF_INET6;
            if (family != AF_UNSPEC && family != af) return invalid();
            family = af;
          }
        
          ifaddrs *list;
          if (!getIfAddrs(&list, error)) return false;
          bool found = false;
          for (auto i = list; i; i = i->ifa_next) {
            auto addr = i->ifa_addr;
            if (!addr || (addr->sa_family != AF_INET && addr->sa_family != AF_INET6) ||
                (family != AF_UNSPEC && family != addr->sa_family)) continue;
            if (index && strcmp(name, i->ifa_name)) continue;
            unsigned device = index ? index : ZiIf::nameToIndex(i->ifa_name);
            if (!device || (scope && device != scope)) continue;
            bool exact = !index && !prefix && (ip.v4() ?
              ip.inAddr().s_addr == reinterpret_cast<sockaddr_in *>(addr)->sin_addr.s_addr :
              ip == ZiIP{reinterpret_cast<sockaddr_in6 *>(addr)->sin6_addr});
            if (!exact) {
              if ((i->ifa_flags & IFF_LOOPBACK) || !(i->ifa_flags & IFF_MULTICAST)) continue;
              if (!index && !matchesNetwork(ip, *i, prefix)) continue;
            }
            if (found && !exact) {
              if (index) {
                // A dual-stack device needs the group family before selection.
                if (ir->ir_addr.ss_family != addr->sa_family) ir->ir_addr = {};
                continue;
              }
              if (device == ir->ir_interface) continue;
              freeifaddrs(list);
              setError(error, ZmqPGM_ERROR_DOMAIN_IF, ZmqPGM_ERROR_INVAL,
                ZmqPGM_TR("Multiple devices match network %s"), name);
              return false;
            }
            ir->ir_interface = device;
            ir->ir_flags = i->ifa_flags;
            strncpyS(ir->ir_name, IF_NAMESIZE, i->ifa_name, _TRUNCATE);
            memcpy(&ir->ir_addr, addr, sockaddrLen(addr));
            found = true;
            if (exact || (index && family != AF_UNSPEC)) break;
          }
          freeifaddrs(list);
          return found || invalid();
        }
        
        '''+s[s.index('/* Parse a multicast address'):]
        s=s.replace('parse_interface(', 'parseInterface(').replace('parse_interface (', 'parseInterface(')
        p.write_text(s)
        PY
        rg 'c_str\(|cstr\(' zu/src/ZuArray.hh | head; rg 'ZmqPGMInet|inetNetwork|inetLnaof|sa6Network|parse_interface\s*\(' zmq_pgm/src; git diff --check; ps -C ninja -o args= | head
    ✓ • 0ms

## Activity

    $ rg -n 'c_str|cstr|operator const|operator .*\*|data\(' zu/src/ZuArray.hh | head -20; rg -n 'ZuArray<char,.*> ' zmq_pgm/src | head; tail -4 arc/zmq/index.md; rg -n 'is_in_net|ifIndex|[Ii]netNetwork|IndexTo|inetLnaof|parseInterface\(' zmq_pgm/src/ZmqPGMIF.cc; rg 'error:' /tmp/pgm-index-removal.log | head
    268:      copyElems(data(), a.data(), length_);
    295:      this->template moveElems<false>(data(), a.data(), length_);
    319:      copyElems(data(), a, length_);
    336:    initElems(data(), length_);
    353:      copyElems(data(), &a[0], length_);
    355:      this->template moveElems<false>(data(), &a[0], length_);
    387:      copyElems(data(), &s[0], length_);
    400:      initElem(data(), ZuFwd<E>(e));
    405:    data()[length_ = ZuUTF<T, AltChar>::cvt({data(), N}, s)] = 0;
    409:    data()[length_ = ZuUTF<T, AltChar>::cvt({data(), N}, {&c, 1})] = 0;
    422:      length_ = ZuPrint<P>::print(reinterpret_cast<char *>(data()), length, p);
    444:      copyElems(data(), a, length_);
    458:      this->template moveElems<false>(data(), a, length_);
    466:      destroyElems(data(), length_);
    479:  ZuInline constexpr auto &&operator *(this auto &&self) {
    485:  ZuInline T *data() { return &data_[0].v; }
    486:  ZuInline const T *data() const { return &data_[0].v; }
    488:  ZuInline auto span() { return ZuSpan(data(), N); }
    489:  ZuInline auto cspan() const { return ZuSpan(data(), length_); }
    493:    data()[length_] = 0;
    zmq_pgm/src/ZmqPGMPacketTest.cc:60:    ZuArray<char, NI_MAXSERV> text;
    zmq_pgm/src/ZmqPGMIF.cc:310:  ZuArray<char, 16> address;
    zmq_pgm/src/ZmqPGMIF.cc:390:        ZuArray<char, IF_NAMESIZE> zone{host};
    - [007 · Hub cache-line alignment](007_hub_alignment/index.md) · 2026-12-22
    - [008 · OpenPGM source layout and licensing](008_openpgm_layout/index.md) · 2026-12-22
    - [009 · OpenPGM build configuration](009_pgm_build_config/index.md) · 2026-12-22
    - [010 · PGM memory and interface lookup](010_pgm_interface_lookup/index.md) · 2026-12-22
    353:static bool parseInterface(
    545:        if (!parseInterface(family, token, &ir, &parseError)) {
    760:        if (!parseInterface(address_family, ir->ir_name, &resolved_interface, error))
    983:            if (!parseInterface(send_gsr->gsr_group.ss_family,
    ✓ • 0ms

## Activity

    $ sed -n '487,508p' zu/src/ZuArray.hh; head -26 zmq_pgm/src/CMakeLists.txt; rg 'class ZuArray' zu/src/ZuArray.hh | head; rg 'ZuArray.hh' zmq_pgm/src/ZmqPGMIF.cc
    
      ZuInline auto span() { return ZuSpan(data(), N); }
      ZuInline auto cspan() const { return ZuSpan(data(), length_); }
    
      const T *terminate() {
        if (ZuUnlikely(length_ >= N)) length_ = N - 1;
        data()[length_] = 0;
        return data();
      }
    
    // comparisons
    
      ZuInline constexpr bool operator !() const { return !length_; }
      ZuOpBool
    
    protected:
      ZuInline constexpr bool same(const Array &a) const { return this == &a; }
      template <typename A>
      ZuInline constexpr bool same(const A &a) const { return false; }
    
    public:
      template <typename A>
    add_library(ZmqPGM MODULE
      ZmqPGM.cc
      ZmqPGMCPU.cc
      ZmqPGMChecksum.cc
      ZmqPGMEngine.cc
      ZmqPGMError.cc
      ZmqPGMGSI.cc
      ZmqPGMGaloisTables.cc
      ZmqPGMGetIfAddrs.cc
      ZmqPGMGetNodeAddr.cc
      ZmqPGMHistogram.cc
      ZmqPGMIF.cc
      ZmqPGMMD5.cc
      ZmqPGMMessages.cc
      ZmqPGMNet.cc
      ZmqPGMPacketParse.cc
      ZmqPGMPacketTest.cc
      ZmqPGMRateControl.cc
      ZmqPGMReceiver.cc
      ZmqPGMRecv.cc
      ZmqPGMReedSolomon.cc
      ZmqPGMRx.cc
      ZmqPGMRxWindow.cc
      ZmqPGMSockaddr.cc
      ZmqPGMSocket.cc
      ZmqPGMSource.cc
    #include <zof/ZuArray.hh>
    ✓ • 0ms

## Activity

    $ head -72 zmq_pgm/test/ZmqPGMTest.cc; tail -28 zmq_pgm/test/ZmqPGMTest.cc; sed -n '302,441p' zmq_pgm/src/ZmqPGMIF.cc; head -10 /tmp/pgm-zi-network.log; rg 'ifIndexto|ZmqPGMIndexTo|ZmqPGMInet|inetNetwork|inet6Network|inetMakeaddr|inet6Lnaof|inetLnaof|sa6Network|bind_interfaces|InterfaceReq' zmq_pgm -g'!**/ext/**' | head; git diff --stat zmq_pgm/src/ZmqPGMIF.cc; cat /proc/net/route | head -4
    //  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
    //  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2
    
    // (c) Copyright 2026 Huw Rogers
    // SPDX-License-Identifier: LGPL-2.1-or-later
    
    #include <errno.h>
    #include <stdlib.h>
    #include <sys/epoll.h>
    #include <sys/syscall.h>
    #include <unistd.h>
    
    #include <zof/ZmScratch.hh>
    #include <zof/ZtString.hh>
    #include <zof/ZfCf.hh>
    
    #include "../../zmq/test/ZmqTest.hh"
    
    using namespace ZuTestUtil;
    using namespace Zmq;
    
    static ZmAtomic<unsigned> refuseProvider;
    
    extern "C" ZuExport_API int epoll_ctl(int epoll, int op, int fd, epoll_event *event) noexcept
    {
      if (op == EPOLL_CTL_ADD && refuseProvider.load_()) {
        sockaddr_in local{};
        socklen_t size = sizeof(local);
        if (!getsockname(fd, reinterpret_cast<sockaddr *>(&local), &size) &&
            size == sizeof(local) && local.sin_family == AF_INET &&
            ntohs(local.sin_port) == 21101 && refuseProvider.xch(0)) {
          errno = ENOSPC;
          return -1;
        }
      }
      return syscall(SYS_epoll_ctl, epoll, op, fd, event);
    }
    
    static auto config(unsigned window = 1024)
    {
      auto network = getenv("ZMQ_NETWORK");
      return ZfCf::scan(ZtString<>{} << "network: \"" <<
        (network ? network : ";239.192.42.1") << "\", port: 21100, udp: 21101, window: " << window);
    }
    
    static void invalidConfig()
    {
      ZuTestScope(invalidConfig);
      ZiMultiplex mx{ZmqTest::params()};
      Hub hub;
      HubCf cf{.module = getenv("ZMQ_MODULE")};
      ZuCheck(!hub.init(cf, &mx, {}));
      const char *invalid[] = {
        "port: 21100",
        "network: \";239.192.42.1\"",
        "network: \";239.192.42.1\", port: 0",
        "network: \";239.192.42.1\", port: 21100, fragment: invalid"
      };
      bool rejected = true;
      for (auto text : invalid) {
        auto [length, node] = ZfCf::scan(text);
        cf.protocolCf = node;
        rejected &= !hub.init(cf, &mx, {});
      }
      ZuCheck(rejected);
    }
    
    static void lifecycle()
    {
      ZuTestScope(lifecycle);
      ZiMultiplex mx{ZmqTest::params()};
      Hub a, b, late;
    
    static void providerRegistrationFailure()
    {
      ZuTestScope(providerRegistrationFailure);
      ZiMultiplex mx{ZmqTest::params()};
      Hub hub;
      auto [length, node] = config();
      HubCf cf{.module = getenv("ZMQ_MODULE"), .protocolCf = node};
      ZuCheck(hub.init(cf, &mx, {}) && mx.start());
      refuseProvider = 1;
      bool started = hub.start();
      bool refused = !refuseProvider.xch(0);
      ZuCheck(!started && refused);
      if (started) ZmqTest::close(hub);
      ZuCheck(mx.stop());
    }
    
    int main(int argc, char **argv)
    {
      parse(argc, argv);
      ZuTestMain();
      ZuTestCall(invalidConfig);
      ZuTestCall(lifecycle);
      ZuTestCall(multicast);
      ZuTestCall(providerBindFailure);
      ZuTestCall(providerRegistrationFailure);
      ZuTestCall(scratchFallback);
    }
              "configuration."));
    }
    
    // PGM accepts abbreviated IPv4 networks such as 10.1 and 10.1.x.x.
    static bool parseNetworkIP(ZiIP &ip, ZuCSpan text)
    {
      if (ZiIP::parse(ip, text)) return true;
      if (!text || text.length() > 15) return false;
      ZuArray<char, 16> address;
      for (unsigned i = 0; i < 4; ++i) {
        if (i) address << '.';
        if (!text) {
          address << '0';
          continue;
        }
        auto part = ZuTokenizer::Delimited<'.'>::next(text);
        if (!part || part.length() > 3) return false;
        if (part == "x" || part == "X") address << '0';
        else address << part;
      }
      return !text && ZiIP::parse(ip, address.cspan());
    }
    
    // An explicit prefix selects a subnet. A bare network address uses the
    // interface's own mask, and a bare host address must match exactly.
    static bool matchesNetwork(const ZiIP &ip, const ifaddrs &iface, unsigned prefix)
    {
      auto bytes = [](const sockaddr *addr) -> const uint8_t * {
        if (addr->sa_family == AF_INET)
          return reinterpret_cast<const uint8_t *>(
            &reinterpret_cast<const sockaddr_in *>(addr)->sin_addr);
        return reinterpret_cast<const sockaddr_in6 *>(addr)->sin6_addr.s6_addr;
      };
      if (!prefix && !iface.ifa_netmask) return false;
      auto local = bytes(iface.ifa_addr);
      auto mask = prefix ? nullptr : bytes(iface.ifa_netmask);
      auto network = ip.v4() ?
        reinterpret_cast<const uint8_t *>(&ip.inAddr()) : ip.in6Addr().s6_addr;
      for (unsigned i = 0, n = ip.v4() ? 4 : 16; i < n; ++i) {
        if (mask) {
          if ((local[i] & mask[i]) != network[i]) return false;
        } else {
          if (!prefix) break;
          unsigned bits = prefix < 8 ? prefix : 8;
          if ((local[i] ^ network[i]) >> (8 - bits)) return false;
          prefix -= bits;
        }
      }
      return true;
    }
    
    static bool parseInterface(
      int family, const char *name, InterfaceSpec *ir, Error **error)
    {
      auto invalid = [name, error]() {
        setError(error, ZmqPGM_ERROR_DOMAIN_IF, ZmqPGM_ERROR_NODEV,
          ZmqPGM_TR("Invalid interface or network %s"), name);
        return false;
      };
      unsigned index = ZiIf::nameToIndex(name);
      unsigned scope = 0, prefix = 0;
      ZiIP ip;
      if (!index) {
        ZuCSpan text{name, strlen(name)};
        bool bracketed = text.length() > 2 && text[0] == '[' && text[text.length() - 1] == ']';
        if (bracketed) text = ZuCSpan{text.data() + 1, text.length() - 2};
        auto length = text.length();
        auto host = ZuTokenizer::Delimited<'/'>::next(text);
        bool cidr = host.length() != length;
        length = host.length();
        auto literal = ZuTokenizer::Delimited<'%'>::next(host);
        bool scoped = literal.length() != length;
        if (!parseNetworkIP(ip, literal)) {
          if (cidr || scoped || bracketed || !literal || ip.resolve(literal) != Zi::OK)
            return invalid();
        }
        if (ip.multicast()) {
          setError(error, ZmqPGM_ERROR_DOMAIN_IF, ZmqPGM_ERROR_XDEV,
            ZmqPGM_TR("Expected an interface, found multicast group %s"), name);
          return false;
        }
        if ((bracketed || scoped) && !ip.v6()) return invalid();
        if (cidr && (!text || text.length() > 3 ||
            Zu_atou(prefix, text.data(), text.length()) != text.length() ||
            !prefix || prefix > (ip.v4() ? 32U : 128U))) return invalid();
        if (scoped) {
          if (!host || host.length() >= IF_NAMESIZE) return invalid();
          if (Zu_atou(scope, host.data(), host.length()) != host.length()) {
            ZuArray<char, IF_NAMESIZE> zone{host};
            scope = ZiIf::nameToIndex(zone.terminate());
          }
          if (!scope) return invalid();
        }
        int af = ip.v4() ? AF_INET : AF_INET6;
        if (family != AF_UNSPEC && family != af) return invalid();
        family = af;
      }
    
      ifaddrs *list;
      if (!getIfAddrs(&list, error)) return false;
      bool found = false;
      for (auto i = list; i; i = i->ifa_next) {
        auto addr = i->ifa_addr;
        if (!addr || (addr->sa_family != AF_INET && addr->sa_family != AF_INET6) ||
            (family != AF_UNSPEC && family != addr->sa_family)) continue;
        if (index && strcmp(name, i->ifa_name)) continue;
        unsigned device = index ? index : ZiIf::nameToIndex(i->ifa_name);
        if (!device || (scope && device != scope)) continue;
        bool exact = !index && !prefix && (ip.v4() ?
          ip.inAddr().s_addr == reinterpret_cast<sockaddr_in *>(addr)->sin_addr.s_addr :
          ip == ZiIP{reinterpret_cast<sockaddr_in6 *>(addr)->sin6_addr});
        if (!exact) {
          if ((i->ifa_flags & IFF_LOOPBACK) || !(i->ifa_flags & IFF_MULTICAST)) continue;
          if (!index && !matchesNetwork(ip, *i, prefix)) continue;
        }
        if (found && !exact) {
          if (index) {
            // A dual-stack device needs the group family before selection.
            if (ir->ir_addr.ss_family != addr->sa_family) ir->ir_addr = {};
            continue;
          }
          if (device == ir->ir_interface) continue;
          freeifaddrs(list);
          setError(error, ZmqPGM_ERROR_DOMAIN_IF, ZmqPGM_ERROR_INVAL,
            ZmqPGM_TR("Multiple devices match network %s"), name);
          return false;
        }
        ir->ir_interface = device;
        ir->ir_flags = i->ifa_flags;
        strncpyS(ir->ir_name, IF_NAMESIZE, i->ifa_name, _TRUNCATE);
        memcpy(&ir->ir_addr, addr, sockaddrLen(addr));
        found = true;
        if (exact || (index && family != AF_UNSPEC)) break;
      }
      freeifaddrs(list);
      return found || invalid();
    }
    
    /* Parse a multicast address or resolve a DNS name through Zi.
     *
    ninja: warning: premature end of file; recovering
    [0/1] Re-running CMake...
    -- Z components: mq_pgm -> u;m;t;e;f;i;mq;mq_pgm
    -- Z unit modules: mq;mq_pgm;i
    -- Z itest modules: mq_pgm;i
    -- Z examples modules: i
    -- Configuring done (0.2s)
    -- Generating done (0.1s)
    -- Build files have been written to: /home/ubuntu/src/z/build/mq
    ninja: warning: premature end of file; recovering
     zmq_pgm/src/ZmqPGMIF.cc | 1216 ++++++-----------------------------------------
     1 file changed, 154 insertions(+), 1062 deletions(-)
    Iface    Destination    Gateway     Flags    RefCnt    Use    Metric    Mask        MTU    Window    IRTT
    ✓ • 0ms

## Activity

    $ git diff -- zmq_pgm/test/ZmqPGMTest.cc | head -80; tail -10 /tmp/pgm-zi-network.log; cat zmq_pgm/src/ZmqPGM.cc | sed -n '55,131p'; rg -n 'ZuArray<char|ZuArray<' zu/test/ZuArrayTest.cc | head; rg -n 'ZmqPGM_ERROR_NOTUNIQ|_XDEV|parse_interface_entity' zmq_pgm/src/ZmqPGMIF.cc; sed -n '55,86p' zmq_pgm/src/ZmqPGMSocket.hh; ls -l build/mq/zmq_pgm/src/libZmqPGM.so; git diff --check
    diff --git a/zmq_pgm/test/ZmqPGMTest.cc b/zmq_pgm/test/ZmqPGMTest.cc
    index cd105fce8..96f405ba4 100644
    --- a/zmq_pgm/test/ZmqPGMTest.cc
    +++ b/zmq_pgm/test/ZmqPGMTest.cc
    @@ -36,11 +36,11 @@ extern "C" ZuExport_API int epoll_ctl(int epoll, int op, int fd, epoll_event *ev
       return syscall(SYS_epoll_ctl, epoll, op, fd, event);
     }
    
    -static auto config()
    +static auto config(unsigned window = 1024)
     {
       auto network = getenv("ZMQ_NETWORK");
       return ZfCf::scan(ZtString<>{} << "network: \"" <<
    -    (network ? network : ";239.192.42.1") << "\", port: 21100, udp: 21101");
    +    (network ? network : ";239.192.42.1") << "\", port: 21100, udp: 21101, window: " << window);
     }
    
     static void invalidConfig()
    @@ -100,15 +100,18 @@ static void multicast()
       ZiMultiplex mx{ZmqTest::params()};
       ZmSemaphore received;
       Hub sender, receiver;
    -  auto [length, node] = config();
    +  ZmRef<Zi::IOBuf> first;
    +  auto [length, node] = config(3);
       HubCf cf{.module = getenv("ZMQ_MODULE"), .protocolCf = node};
       HubHandler handler;
       handler.routeFn = [](Hub *hub, RxMsg *msg, ZuSpan<uint8_t>) {
         msg->feed = hub->findFeed("prices");
         msg->topic = msg->feed->findTopic("IBM");
       };
    -  handler.dataFn = [&received](Sub *, RxMsg *msg, ZuSpan<uint8_t>) {
    -    if (msg->buf->cspan() == "IBM 123.45") received.post();
    +  handler.dataFn = [&received, &first](Sub *, RxMsg *msg, ZuSpan<uint8_t>) {
    +    if (!first) first = msg->buf;
    +    if (msg->buf->cspan() == "IBM 123.45" || msg->buf->cspan() == "IBM 123.46")
    +      received.post();
       };
       ZuCheckRT(sender.init(cf, &mx, {}), return);
       cf.rx = "rxB";
    @@ -124,12 +127,19 @@ static void multicast()
       bool tx = rx && sender.start();
       ZuCheckRT(rx && tx);
       if (tx) {
    -    auto stream = sender.send(feed, topic, {});
    -    stream << "IBM 123.45";
    -    ZuCheckRT(stream.flush() && !received.timedwait(Zm::now(5)));
    +    // Retain the first delivery through two complete turns of both windows.
    +    for (unsigned i = 0; i < 7; ++i) {
    +      auto stream = sender.send(feed, topic, {});
    +      stream << (i ? "IBM 123.46" : "IBM 123.45");
    +      bool delivered = stream.flush() && !received.timedwait(Zm::now(5));
    +      ZuCheckRT(delivered);
    +      if (!delivered) break;
    +    }
         ZmqTest::close(sender);
       }
       if (rx) ZmqTest::close(receiver);
    +  ZuCheckRT(first && first->cspan() == "IBM 123.45");
    +  first = nullptr;
       ZuCheckRT(mx.stop());
     }
    
    [3/38] Linking CXX shared library zmq/src/libZmq-0.1.0.so
    [4/38] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMChecksum.cc.o
    [5/38] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMCPU.cc.o
    [6/38] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMError.cc.o
    [7/38] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMGSI.cc.o
    [8/38] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMEngine.cc.o
    [9/38] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGM.cc.o
    [10/38] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMGaloisTables.cc.o
    [11/38] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMGetIfAddrs.cc.o
    [12/38] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMGetNodeAddr.cc.o
        PGMImpl::shutdown();
      }
    }
    
    bool PGM::init(Hub *hub, const ZfCf::AnyNode *config, ZiMultiplex *mx)
    {
      PGMCf cf;
      try {
        ZfCf::handler<PGMCf>(config).load(cf);
      } catch (const ZeException &) {
        return false;
      }
      if (!cf.network || cf.port <= 0 || cf.port > 65535 ||
          cf.udp < 0 || cf.udp > 65535 || cf.window <= 0 ||
          unsigned(cf.window) >= (UINT32_MAX / 2) - 1 || cf.rate < 0) return false;
      m_hub = hub;
      m_mx = mx;
      m_fragment = cf.fragment;
      m_udpPort = cf.udp;
      {
        auto e = engine();
        ZmGuard<ZmLock> guard(e->lock);
        {
          auto i = e->instances.citer();
          while (auto node = i()) {
        auto p = node->data();
        if (p->m_mx != mx) continue;
        auto other = p->m_hub;
        if (hub->rx() == other->rx() || hub->rx() == other->tx() ||
            hub->tx() == other->rx() || hub->tx() == other->tx()) return false;
          }
        }
        if (!(m_init = PGMImpl::init(nullptr))) return false;
        e->instances.push(this);
      }
      if (!PGMImpl::getAddrInfo(cf.network, nullptr, &m_addr, nullptr) ||
          m_addr->sendGroups.length() != 1 || m_addr->recvGroups.length() != 1)
        return false;
      auto &group = m_addr->sendGroups[0];
      auto socket = m_socket = PGMImpl::Socket::create(group.gsr_group.ss_family);
      socket->udp_encap_ucast_port = socket->udp_encap_mcast_port = cf.udp;
      socket->appAllocator = hub->allocator();
      socket->max_tpdu = 1500;
      socket->txw_sqns = socket->rxw_sqns = cf.window;
      socket->txw_max_rte = cf.rate;
      socket->is_controlled_odata = socket->is_controlled_rdata = cf.rate != 0;
      socket->spm_ambient_interval = ZmqPGM_SECS(10);
      // Fast initial loss discovery followed by ambient source announcements.
      constexpr unsigned heartbeat[] = {100000, 100000, 200000, 400000, 800000, 1600000};
      socket->heartbeat.length(sizeof(heartbeat) / sizeof(heartbeat[0]), true);
      for (unsigned i = 0; i < socket->heartbeat.length(); ++i)
        socket->heartbeat[i] = heartbeat[i];
      socket->peer_expiry = ZmqPGM_SECS(300);
      socket->spmr_expiry = ZmqPGM_MSECS(250);
      socket->nak_bo_ivl = ZmqPGM_MSECS(20);
      socket->nak_rpt_ivl = socket->nak_rdata_ivl = ZmqPGM_MSECS(100);
      socket->nak_data_retries = socket->nak_ncf_retries = 5;
    
      PGMImpl::SockAddr addr{};
      addr.sa_port = cf.port;
      if (!addr.sa_addr.gsi.create_from_hostname(nullptr) ||
          !socket->bindInterfaces(addr, group.gsr_addr, nullptr) ||
          !socket->configureGroups(group, m_addr->recvGroups[0]))
        return false;
      m_datagramAllocator = mx->allocator<Zi::IOBufType::Rx, ZiIOBuf, 2048,
        ZiIOBuf_DefltAlign, ZuStringT<"Zmq.PGM.DatagramRx">>();
      if (m_udpPort)
        socket->wireAllocator = mx->allocator<Zi::IOBufType::TxUDP, ZiIOBuf, 2048,
          ZiIOBuf_DefltAlign, ZuStringT<"Zmq.PGM.DatagramTx">>(cf.window + 128);
      else
        socket->wireAllocator = mx->allocator<Zi::IOBufType::TxRaw, ZiIOBuf, 2048,
          ZiIOBuf_DefltAlign, ZuStringT<"Zmq.PGM.DatagramTx">>(cf.window + 128);
      return m_datagramAllocator && socket->wireAllocator;
    }
    
    bool PGM::start()
    {
    86:  ZuArray<int, 6> a;
    94:  ZuArray<int, 6> a;
    109:  ZuArray<int, 6> a;
    117:  ZuArray<int, 7> a;
    141:  ZuArray<int, 6> a;
    178:  ZuArray<int, 6> a;
    180:  ZuArray<int, 3> prefix;
    182:  ZuArray<int, 3> mismatch;
    221:    ZuArray<I, 5> a;
    232:    ZuArray<I, 4> a;
    379:      setError(error, ZmqPGM_ERROR_DOMAIN_IF, ZmqPGM_ERROR_XDEV,
    531:parse_interface_entity(int family, const char* entity, Interfaces& interfaces, Error** error)
    546:            if (!parseError || parseError->code != ZmqPGM_ERROR_NOTUNIQ) {
    1125:            if (parse_interface_entity (family, entity, source_list, &sub_error))
    1127:            if (!(sub_error && ZmqPGM_ERROR_XDEV == sub_error->code))
    1130:                if (!(sub_error && ZmqPGM_ERROR_NOTUNIQ == sub_error->code))
    1150:            if (!parse_interface_entity (family, NULL, source_list, &sub_error) &&
    1151:                !(sub_error && ZmqPGM_ERROR_NOTUNIQ == sub_error->code))
    1181:            if (!parse_interface_entity (family, NULL, source_list, error))
    {
        uint32_t        gsr_interface;    /* interface index */
        struct sockaddr_storage    gsr_group;    /* group address */
        struct sockaddr_storage    gsr_source;    /* group source */
        struct sockaddr_storage    gsr_addr;    /* interface address */
    };
    
    struct AddrInfo : ZmHeap<AddrInfo> {
        friend ZuStringT<"Zmq.PGM.AddrInfo"> ZmHeapID(AddrInfo*);
        sa_family_t    ai_family = {};
        using Groups = ZtArray<GroupSourceReq, ZtArrayHeapID<"Zmq.PGM.Group">>;
        Groups        recvGroups;
        Groups        sendGroups;
    };
    
    ZtEnumNS(, IOStatus, uint8_t,
        Error, Normal, Reset, Fin, EndOfStream, WouldBlock, RateLimited, TimerPending,
          Congestion);
    
    /* Socket count for event handlers */
    
    bool getAddrInfo (const char*__restrict__, const struct AddrInfo*const __restrict__,
      struct AddrInfo**__restrict__, Error**__restrict__);
    void freeAddrInfo (struct AddrInfo*);
    
    #if defined( POLLIN ) && defined( POLLOUT )
    #endif
    #if defined( _WIN32 ) && ( _WIN32_WINNT >= 0x0600 )
    #endif
    #if defined( EPOLLIN ) && defined( EPOLLOUT )
    #endif
    
    -rwxrwxr-x 1 ubuntu ubuntu 6125744 Dec 22 12:44 build/mq/zmq_pgm/src/libZmqPGM.so
    ✓ • 0ms

## Activity

    $ tail -12 /tmp/pgm-zi-network.log; rg 'error:' /tmp/pgm-zi-network.log | head; rg -n 'ZmqPGM_ERROR_NOTUNIQ' zmq_pgm/src; sed -n '525,562p;1115,1165p' zmq_pgm/src/ZmqPGMIF.cc; cat /etc/hosts | grep -F "$(hostname)" | cut -f1 | head -1; ls -a arc/zmq/ | tail -5; ps -C ninja -o args= | head
    [8/38] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMEngine.cc.o
    [9/38] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGM.cc.o
    [10/38] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMGaloisTables.cc.o
    [11/38] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMGetIfAddrs.cc.o
    [12/38] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMGetNodeAddr.cc.o
    [13/38] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMHistogram.cc.o
    [14/38] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMIF.cc.o
    [15/38] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMMD5.cc.o
    [16/38] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMMessages.cc.o
    [17/38] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMNet.cc.o
    [18/38] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMPacketTest.cc.o
    [19/38] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMRateControl.cc.o
    zmq_pgm/src/ZmqPGMError.hh:74:    ZmqPGM_ERROR_NOTUNIQ,
    zmq_pgm/src/ZmqPGMIF.cc:546:            if (!parseError || parseError->code != ZmqPGM_ERROR_NOTUNIQ) {
    zmq_pgm/src/ZmqPGMIF.cc:1130:                if (!(sub_error && ZmqPGM_ERROR_NOTUNIQ == sub_error->code))
    zmq_pgm/src/ZmqPGMIF.cc:1151:                !(sub_error && ZmqPGM_ERROR_NOTUNIQ == sub_error->code))
    zmq_pgm/src/ZmqPGMError.cc:245:        return ZmqPGM_ERROR_NOTUNIQ;
        }
        tokens.push(rest);
        return tokens;
    }
    
    static bool
    parse_interface_entity(int family, const char* entity, Interfaces& interfaces, Error** error)
    {
        ZmAssert(!interfaces);
        if (!entity) {
            InterfaceSpec ir{};
            ir.ir_addr.ss_family = family;
            interfaces.push(ir);
            return true;
        }
    
        for (auto field : groupTokens(ZuCSpan{entity, strlen(entity)})) {
            ZtString<> token = field;
            InterfaceSpec ir{};
            Error* parseError = nullptr;
            if (!parseInterface(family, token, &ir, &parseError)) {
                if (!parseError || parseError->code != ZmqPGM_ERROR_NOTUNIQ) {
                    propagateError(error, parseError);
                    interfaces.clear();
                    return false;
                }
                ir.ir_addr.ss_family = AF_UNSPEC;
                errorFree(parseError);
            }
            interfaces.push(ir);
        }
        return true;
    }
    
    /* With type-punning safe code copy the default multicast group into the provided
     * sockaddr pointer.  The compiler will clean up the redundancy.
     */
    static
            for (unsigned char byte : field) {
                if (is_network_char(family, byte)) continue;
                setError(error, ZmqPGM_ERROR_DOMAIN_IF, ZmqPGM_ERROR_INVAL,
                    ZmqPGM_TR("'%c' is not a valid character."), byte);
                goto free_lists;
            }
            ZtString<> token = field;
            const char* entity = field ? static_cast<const char*>(token) : nullptr;
            switch (ec++) {
            case ENTITY_INTERFACE:
                if (parse_interface_entity (family, entity, source_list, &sub_error))
                    break;
                if (!(sub_error && ZmqPGM_ERROR_XDEV == sub_error->code))
                {
    /* fall through on multicast */
                    if (!(sub_error && ZmqPGM_ERROR_NOTUNIQ == sub_error->code))
                    {
                        propagateError (error, sub_error);
                        goto free_lists;
                    }
                    clearError (&sub_error);
    
    /* FIXME: too many interfaces */
                    if (source_list.length() > 1) {
                        setError (error,
                                 ZmqPGM_ERROR_DOMAIN_IF,
                                 ZmqPGM_ERROR_INVAL,
                                 ZmqPGM_TR("Send group list contains more "
                                   "than one entity."));
                        goto free_lists;
                    }
                    break;
                }
                clearError (&sub_error);
                source_list.clear();
                if (!parse_interface_entity (family, NULL, source_list, &sub_error) &&
                    !(sub_error && ZmqPGM_ERROR_NOTUNIQ == sub_error->code))
                {
                    propagateError (error, sub_error);
                    goto free_lists;
                }
                ec++;
                /* fallthrough */
    
            case ENTITY_RECEIVE:
                if (!parse_receive_entity (family, entity, source_list, recv_list, error))
                    goto free_lists;
                break;
    
            case ENTITY_SEND:
                if (!parse_send_entity (family, entity, source_list, recv_list, send_list,
    007_hub_alignment
    008_openpgm_layout
    009_pgm_build_config
    010_pgm_interface_lookup
    index.md
    ✓ • 0ms

## Activity

    $ rg -n 'propagateError|setError \(' zmq_pgm/src/ZmqPGMError.cc -A25 | head -53; rg -n 'IF_DEBUG|errno|EAI_|netdb|inet_ntoa|inetNtop|inetPton' zmq_pgm/src/ZmqPGMIF.cc; sed -n '1174,1220p' zmq_pgm/src/ZmqPGMIF.cc; tail -5 /tmp/pgm-zi-network.log; rg -n 'Network\b' zmq_pgm/src/ZmqPGM.cc | head
    73:setError (
    74-    Error** __restrict__    err,
    75-    const int        error_domain,
    76-    const int        error_code,
    77-    const char*   __restrict__    format,
    78-    ...
    79-    )
    80-{
    81-    Error *new_err;
    82-    va_list args;
    83-
    84-    if (NULL == err)
    85-        return;
    86-
    87-    va_start (args, format);
    88-    new_err = errorNewValist (error_domain, error_code, format, args);
    89-    va_end (args);
    90-
    91-    if (NULL == *err)
    92-        *err = new_err;
    93-    else {
    94-        ZmqPGM_WARN (ZmqPGM_TR(ERROR_OVERWRITTEN_WARNING), new_err->message.ndata());
    95-        errorFree(new_err);
    96-    }
    97-}
    98-
    --
    100:propagateError (
    101-    Error** __restrict__    dest,
    102-    Error*  __restrict__    src
    103-    )
    104-{
    105-    if (!(src != NULL)) return;
    106-
    107-    if (NULL == dest) {
    108-        if (src)
    109-            errorFree (src);
    110-        return;
    111-    } else {
    112-        if (NULL != *dest) {
    113-            ZmqPGM_WARN (ZmqPGM_TR(ERROR_OVERWRITTEN_WARNING), src->message.ndata());
    114-            errorFree(src);
    115-        } else {
    116-            *dest = src;
    117-        }
    118-    }
    119-}
    120-
    121-void
    122-clearError (
    123-    Error**    err
    124-    )
    125-{
    26:#include <errno.h>
    36:#    include <netdb.h>        /* _GNU_SOURCE for EAI_NODATA */
    52:#define IF_DEBUG
            }
        }
    
        while (ec <= ENTITY_SEND)
        {
            switch (ec++) {
            case ENTITY_INTERFACE:
                if (!parse_interface_entity (family, NULL, source_list, error))
                    goto free_lists;
                break;
    
            case ENTITY_RECEIVE:
                if (!parse_receive_entity (family, NULL, source_list, recv_list, error))
                    goto free_lists;
                break;
    
            case ENTITY_SEND:
                if (!parse_send_entity (family, NULL, source_list, recv_list, send_list,
                  error))
                    goto free_lists;
                break;
    
            default:
                ZmAssert(false);
                break;
            }
        }
    
        if (source_list.length() > 1)
            goto free_lists;
    
    /* cleanup source interface list */
        source_list.clear();
    
        return true;
    
    free_lists:
        source_list.clear();
        recv_list.clear();
        send_list.clear();
        return false;
    }
    
    /* create pgm_group_source_req as used by pgm_transport_create which specify port, address &
     * interface.
     * gsr_source is copied from gsr_group for ASM, caller needs to populate gsr_source for SSM.
     *
    [20/38] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMReedSolomon.cc.o
    [21/38] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMRecv.cc.o
    [22/38] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMPacketParse.cc.o
    [23/38] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMReceiver.cc.o
    [24/38] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMSockaddr.cc.o
    19:  using Network = ZtString<ZtStringHeapID<"Zmq.PGM.Network">>;
    20:  Network    network;
    ✓ • 0ms

## Activity

    $ sed -i 's/zone.c_str()/zone.terminate()/; s/ZiIP::parse(ip, address)/ZiIP::parse(ip, address.cspan())/' zmq_pgm/src/ZmqPGMIF.cc
        export ZPROVE_JS="$PWD/deps/pnpm/zverify/pnpm-274853ba902d433fd557/node_modules/zprove/bin/zprove.js"; cmake --build build/mq --target zmq_pgm-unit-tests -j6 > /tmp/pgm-zi-network.log 2>&1; status=$?; tail -18 /tmp/pgm-zi-network.log; exit $status
    [20/38] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMReedSolomon.cc.o
    [21/38] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMRecv.cc.o
    [22/38] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMPacketParse.cc.o
    [23/38] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMReceiver.cc.o
    [24/38] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMSockaddr.cc.o
    [25/38] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMRx.cc.o
    [26/38] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMRxWindow.cc.o
    [27/38] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMSocket.cc.o
    [28/38] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMSource.cc.o
    [29/38] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMTSI.cc.o
    [30/38] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMVersion.cc.o
    [31/38] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMTimer.cc.o
    [32/38] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMTxWindow.cc.o
    [33/38] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMTx.cc.o
    [34/38] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMWsaError.cc.o
    [35/38] Linking CXX shared module zmq_pgm/src/libZmqPGM.so
    [36/38] Building CXX object zmq_pgm/test/CMakeFiles/ZmqPGMTest.dir/ZmqPGMTest.cc.o
    [37/38] Linking CXX executable bin/ZmqPGMTest
    ✓ • 38.51s

## Activity

    $ python3 - <<'PY'
        from pathlib import Path
        p=Path('zmq_pgm/src/ZmqPGMIF.cc')
        s=p.read_text().replace('#include <errno.h>\n','').replace('#define IF_DEBUG\n\n','').replace('#\tinclude <netdb.h>\t\t/* _GNU_SOURCE for EAI_NODATA */','#\tinclude <netdb.h>')
        a=s.index('\t\tError* parseError = nullptr;');b=s.index('\t\tinterfaces.push(ir);',a)
        s=s[:a]+'''\t\tif (!parseInterface(family, token, &ir, error)) {
        \t\t\tinterfaces.clear();
        \t\t\treturn false;
        \t\t}
        '''+s[b:]
        a=s.index('\t\t\tif (!(sub_error && ZmqPGM_ERROR_XDEV');b=s.index('\t\t\tec++;',a)
        s=s[:a]+'''\t\t\tif (!sub_error || sub_error->code != ZmqPGM_ERROR_XDEV) {
        \t\t\t\tpropagateError(error, sub_error);
        \t\t\t\tgoto free_lists;
        \t\t\t}
        \t\t\t// A multicast group alone implies the default interface.
        \t\t\tclearError(&sub_error);
        \t\t\tif (!parse_interface_entity(family, nullptr, source_list, error))
        \t\t\t\tgoto free_lists;
        '''+s[b:]
        s=s.replace('  if (!text || text.length() > 15) return false;', "  if (!text || text.length() > 15 || text[text.length() - 1] == '.') return false;")
        s=s.replace('        !prefix || prefix > (ip.v4() ? 32U : 128U))) return invalid();','        !prefix || prefix > (ip.v4() ? 32U : 128U))) return invalid();')
        s=s.replace('  return found || invalid();','  if (!found) return invalid();\n  return true;')
        p.write_text(s)
        p=Path('zmq_pgm/test/ZmqPGMTest.cc')
        s=p.read_text();a=s.index('    "port: 21100",')+len('    "port: 21100",')
        s=s[:a]+r'''
            "network: \"192.0.2.1/33;239.192.42.1\", port: 21100",
            "network: \"[fe80::1%lo/129];ff08::1\", port: 21100",
            "network: \"127.0.0.1%lo;239.192.42.1\", port: 21100",
            "network: \"127.0.0.1;ff08::1\", port: 21100",'''+s[a:]
        p.write_text(s)
        PY
        tail -6 /tmp/pgm-zi-network.log; git diff --check; cat zmq_pgm/src/ZmqPGMIF.cc | sed -n '517,560p'; rg -n 'send_req|recv_req|bindInterfaces|IndexTo|ZmqPGMInet' zmq_pgm/src
    [32/38] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMTxWindow.cc.o
    [33/38] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMTx.cc.o
    [34/38] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMWsaError.cc.o
    [35/38] Linking CXX shared module zmq_pgm/src/libZmqPGM.so
    [36/38] Building CXX object zmq_pgm/test/CMakeFiles/ZmqPGMTest.dir/ZmqPGMTest.cc.o
    [37/38] Linking CXX executable bin/ZmqPGMTest
        while (tokens.length() < 9) {
            auto size = rest.length();
            auto field = ZuTokenizer::Delimited<','>::next(rest);
            tokens.push(field);
            if (field.length() == size) return tokens;
            if (!rest) break;
        }
        tokens.push(rest);
        return tokens;
    }
    
    static bool
    parse_interface_entity(int family, const char* entity, Interfaces& interfaces, Error** error)
    {
        ZmAssert(!interfaces);
        if (!entity) {
            InterfaceSpec ir{};
            ir.ir_addr.ss_family = family;
            interfaces.push(ir);
            return true;
        }
    
        for (auto field : groupTokens(ZuCSpan{entity, strlen(entity)})) {
            ZtString<> token = field;
            InterfaceSpec ir{};
            if (!parseInterface(family, token, &ir, error)) {
                interfaces.clear();
                return false;
            }
            interfaces.push(ir);
        }
        return true;
    }
    
    /* With type-punning safe code copy the default multicast group into the provided
     * sockaddr pointer.  The compiler will clean up the redundancy.
     */
    static
    bool
    set_default_multicast_group (
        int family,
        struct sockaddr* sa
        )
    {
    zmq_pgm/src/ZmqPGMSocket_.hh:203:    bool bindInterfaces(const SockAddr &address, const sockaddr_storage &source, Error **error);
    zmq_pgm/src/ZmqPGM.cc:116:      !socket->bindInterfaces(addr, group.gsr_addr, nullptr) ||
    zmq_pgm/src/ZmqPGMSocket.cc:132:bool Socket::bindInterfaces(
    ✓ • 0ms

## Activity

    $ tail -4 /tmp/pgm-zi-network.log; sed -n '52,67p' zmq_pgm/test/ZmqPGMTest.cc; git diff --numstat | grep -E 'Inet|IndexTo|PGMIF'; sed -n '25,49p' zmq_pgm/src/ZmqPGMIF.cc; git status --short | grep arc/
    ninja: warning: premature end of file; recovering
      ZuCheck(!hub.init(cf, &mx, {}));
      const char *invalid[] = {
        "port: 21100",
        "network: \"192.0.2.1/33;239.192.42.1\", port: 21100",
        "network: \"[fe80::1%lo/129];ff08::1\", port: 21100",
        "network: \"127.0.0.1%lo;239.192.42.1\", port: 21100",
        "network: \"127.0.0.1;ff08::1\", port: 21100",
        "network: \";239.192.42.1\"",
        "network: \";239.192.42.1\", port: 0",
        "network: \";239.192.42.1\", port: 21100, fragment: invalid"
      };
      bool rejected = true;
      for (auto text : invalid) {
        auto [length, node] = ZfCf::scan(text);
        cf.protocolCf = node;
        rejected &= !hub.init(cf, &mx, {});
    164    1101    zmq_pgm/src/ZmqPGMIF.cc
    0    110    zmq_pgm/src/ZmqPGMIndexToAddr.cc
    0    43    zmq_pgm/src/ZmqPGMIndexToAddr_.hh
    0    64    zmq_pgm/src/ZmqPGMIndexToName.cc
    0    38    zmq_pgm/src/ZmqPGMIndexToName_.hh
    0    87    zmq_pgm/src/ZmqPGMInetLnaOf.cc
    0    36    zmq_pgm/src/ZmqPGMInetLnaOf_.hh
    0    353    zmq_pgm/src/ZmqPGMInetNetwork.cc
    0    44    zmq_pgm/src/ZmqPGMInetNetwork_.hh
    
    #include <ctype.h>
    #include <stdio.h>
    #ifndef _WIN32
    #ifdef _AIX
    #       define IP_MULTICAST
    #endif
    #    include <arpa/inet.h>
    #    include <sys/types.h>
    #    include <sys/socket.h>
    #    include <netdb.h>
    #endif
    #include <zof/ZuArray.hh>
    #include <zof/Zu_aton.hh>
    #include <zof/ZuTokenizer.hh>
    #include <zof/ZtArray.hh>
    #include <zof/ZtString.hh>
    #include <zof/ZiIf.hh>
    #include <zof/ZiIP.hh>
    
    #include "ZmqPGMI18n_.hh"
    #include "ZmqPGMFramework_.hh"
    #include "ZmqPGMIF.hh"
    
    namespace Zmq::PGMImpl {
     M arc/zmq/index.md
    ?? arc/zmq/009_pgm_build_config/
    ?? arc/zmq/010_pgm_interface_lookup/
    ✓ • 0ms

## Activity

    $ tail -4 /tmp/pgm-zi-network.log; rg 'parse\(|filter|testName|--test' zu/src/ZuTestUtil.hh | head -20; rg 'ZmqPGMIndexTo|ZmqPGMInet|ifIndextoaddr|ifIndextoname|inetLnaof|inet6Lnaof|inetNetwork|inet6Network|sa6Network|inetMakeaddr' zmq_pgm --glob '!**/ext/**' || true; git diff --check; head -30 zmq_pgm/PROVENANCE.md; sed -n '24,58p' zmq_pgm/README.md; git diff -- zmq_pgm/src/ZmqPGMSocket.cc | tail -100; head -15 /tmp/pgm-zi-network.log
    [5/37] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMEngine.cc.o
    [6/37] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMCPU.cc.o
    [7/37] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMChecksum.cc.o
    [8/37] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMGSI.cc.o
    inline bool parse(int argc, char **argv)
    # OpenPGM provenance
    
    The canonical origin of this C++ fork is [OpenPGM](https://github.com/steve-o/openpgm).
    The repository pins [release 5.3.128](https://github.com/steve-o/openpgm/tree/cd3456a5c437bb542d9af2a37778ec7941dc05a5/openpgm/pgm)
    at `cd3456a5c437bb542d9af2a37778ec7941dc05a5` in `zmq_pgm/ext/openpgm`.
    See the upstream [license notice](LICENSE) and [LGPL text](COPYING).
    
    Paths in the first column are relative to upstream `openpgm/pgm`.
    The second column names files in `zmq_pgm/src` or describes their replacements.
    The source files retain their copyright notices. The Galois table uses
    upstream data with C++ linkage.
    The version translation unit was generated with
    `SOURCE_DATE_EPOCH=1598843649`. The module builds both inputs directly.
    
    The port carries the checksum, header and option initialization changes from
    `ext/openpgm.patch`. The module
    contains the C++ packet, window, repair and platform code. The interoperability
    peer builds separately from canonical OpenPGM.
    
    The packet parse and timer declarations from `include/impl/packet_parse.h`
    and `include/impl/timer.h` moved to their owning types. The old byte-order,
    compiler and integer compatibility headers were replaced by Zu and standard
    C++ declarations. Zm, Zt and typed owner records replace the upstream
    containers, clock and synchronization code.
    
    The port uses the Linux interface list directly and releases it with
    `freeifaddrs`. This removes the private address copies and the remaining
    OpenPGM allocation wrappers. `ZiIf::nameToIndex` handles device names.
    `ZiIP` and `ZiSockAddr` replace the network alias database for group and
    host lookup. The table covers the sources still built.
    ## Configuration
    
    Set `Zmq::HubCf::protocolCf` to the PGM configuration node and
    `Zmq::HubCf::module` to the path to `libZmqPGM.so`. For example, pass the
    resulting node from `ZfCf::scan()` on this configuration to the
    [Zmq Hub](../zmq/README.md).
    
    ```text
    network: "eth0;239.192.42.2",
    port: 21200,
    udp: 21201,
    fragment: false
    ```
    
    `network` and `port` are required. Omit `udp` or set it to zero for native
    PGM. The `window` defaults to 1,024 packets, and a zero `rate` leaves the
    sender uncapped. Set the Hub's `rx` and `tx`
    to two isolated worker names on the supplied multiplexer. Each OpenPGM
    Hub needs its own pair, separate from Zi's reserved threads. This backend
    maps a Hub to one multicast group. Application framing supplies the
    feed and topic for each publication.
    
    Use an interface and multicast group reachable by all participants.
    Specify a device name or local address before the semicolon. An empty
    interface selects an active multicast-capable interface of the requested
    family, preferring a non-link-local address. Specify the interface explicitly
    on hosts with multiple eligible devices. Hostnames use the first address
    returned by Zi. Use a multicast address or DNS name for the group.
    The module no longer reads `PGM_NETDB` or the system network alias database.
    Choose the same PGM destination port and UDP encapsulation port on each
    participant. Native PGM on the epoll provider requires raw socket permission
    on Linux. With Zutcp, configure the packet device before initializing the Hub.
    Local UDP multicast reaches all joined Hubs.
    OpenPGM's UDP repair requests are unicast to the sender's host and
    encapsulation port. For deployments that rely on repair, put UDP senders
      */
    
    -#ifdef ZmqPGM_HAVE_CONFIG
    -#    include <ZmqPGMConfig.hh>
    -#endif
     #include <errno.h>
     #include <stdio.h>
     #include "ZmqPGMI18n_.hh"
    @@ -79,11 +76,6 @@ Socket::~Socket()
         if (is_controlled_spm) rate_control.destroy();
         if (is_controlled_odata) odata_rate_control.destroy();
         if (is_controlled_rdata) rdata_rate_control.destroy();
    -    if (rx_buffer) {
    -        ZmqPGM_LOG_DEBUG ("freeing receive buffer.");
    -        rx_buffer->release();
    -        rx_buffer = NULL;
    -    }
         ZmqPGM_LOG_DEBUG ("freeing sock locks.");
    
    
    @@ -137,25 +129,11 @@ Socket::sendDelay(bool receive)
         return delay;
     }
    
    -bool
    -Socket::bind_interfaces(
    -    const struct SockAddr*const __restrict__ sockaddr,
    -    const socklen_t                   sockaddrlen,
    -    const struct InterfaceReq*const send_req,
    -      /* only use gr_interface and gr_group::sin6_scope */
    -    const socklen_t                   send_req_len,
    -    const struct InterfaceReq*const recv_req,
    -    const socklen_t                   recv_req_len,
    -    Error**              __restrict__ error            /* maybe NULL */
    -    )
    +bool Socket::bindInterfaces(
    +  const SockAddr &address, const sockaddr_storage &source, Error **error)
     {
    -    if (!(NULL != sockaddr)) return false;
    -    if (!(0 != sockaddrlen)) return false;
    -    if (sockaddr->sa_addr.sport && sockaddr->sa_addr.sport == sockaddr->sa_port) return false;
    -    if (!(NULL != send_req)) return false;
    -    if (!(sizeof(struct InterfaceReq) == send_req_len)) return false;
    -    if (!(NULL != recv_req)) return false;
    -    if (!(sizeof(struct InterfaceReq) == recv_req_len)) return false;
    +  if (source.ss_family != family) return false;
    +  if (address.sa_addr.sport && address.sa_addr.sport == address.sa_port) return false;
    
         if (lock.trylock())
             return false;
    @@ -284,15 +262,8 @@ Socket::bind_interfaces(
             }
         }
    
    -    ZmqPGM_LOG_DEBUG
    -      ("bind3 (sock:%p sockaddr:%p sockaddrlen:%u send-req:%p send-req-len:%u recv-req:%p "
    -      "recv-req-len:%u error:%p)",
    -         (const void*)this, (const void*)sockaddr, (unsigned)sockaddrlen,
    -           (const void*)send_req, (unsigned)send_req_len, (const void*)recv_req,
    -           (unsigned)recv_req_len, (const void*)error);
    -
    -    tsi = sockaddr->sa_addr;
    -    dport = sockaddr->sa_port;
    +    tsi = address.sa_addr;
    +    dport = address.sa_port;
         if (!tsi.sport) {
             do {
                 tsi.sport = rand_.randInt(UINT16_MAX - 1);
    @@ -349,19 +320,14 @@ Socket::bind_interfaces(
                                 rs_n,
                                 rs_k);
             ZmAssert(NULL != window);
    +        window->appAllocator = appAllocator;
         }
    
     /* create peer list */
         if (can_recv_data) peerIndex = new PeerIndex{};
    
     /* The source address is carried in SPMs. Binding and membership belong to Zi. */
    -    if (send_req->ir_address.ss_family == family)
    -        send_addr = send_req->ir_address;
    -    else if (!ifIndextoaddr(send_req->ir_interface, family, send_req->ir_scope_id,
    -            reinterpret_cast<struct sockaddr*>(&send_addr), error)) {
    -        lock.unlock();
    -        return false;
    -    }
    +    send_addr = source;
         auto addr = reinterpret_cast<struct sockaddr*>(&send_addr);
         bool wildcard = family == AF_INET ?
             !reinterpret_cast<sockaddr_in*>(addr)->sin_addr.s_addr :
    @@ -401,9 +367,6 @@ Socket::bind_interfaces(
             }
         }
    
    -/* allocate first incoming packet buffer */
    -    rx_buffer = PacketBuf::alloc(0);
    -
     /* bind complete */
         is_bound = true;
    
    ninja: warning: premature end of file; recovering
    [1/37] Building CXX object zi/src/CMakeFiles/Zi.dir/ZiIf.cc.o
    [2/37] Linking CXX shared library zi/src/libZi-0.1.0.so
    [3/37] Linking CXX shared library zmq/src/libZmq-0.1.0.so
    [4/37] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMError.cc.o
    [5/37] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMEngine.cc.o
    [6/37] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMCPU.cc.o
    [7/37] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMChecksum.cc.o
    [8/37] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMGSI.cc.o
    ✓ • 11ms

## Activity

    $ rg -n -A65 'inline bool parse\(' zu/src/ZuTestUtil.hh | head -66; tail -4 /tmp/pgm-zi-network.log; rg 'ZmqPGMInet|ZmqPGMIndexTo' build/mq/build.ninja | wc -l; git diff --check; ls arc/zmq/ | tail -4; sed -n '1194,1249p' zmq_pgm/src/ZmqPGMIF.cc; head -32 zmq_pgm/src/ZmqPGMIF.hh | tail -10
    61:inline bool parse(int argc, char **argv)
    62-{
    63-  verbose = !::getenv("HARNESS_ACTIVE");
    64-  for (int i = 1; i < argc; i++) {
    65-    if (!strcmp(argv[i], "-q")) {
    66-      verbose = false;
    67-      return true;
    68-    }
    69-    ZuCSpan argv0 = argv[0];
    70-    for (int i = argv0.length(); --i >= 0; ) {
    71-      auto c = argv0[i];
    72-      if (c == '/'
    73-#ifdef _WIN32
    74-    || c == '\\'
    75-#endif
    76-    ) {
    77-    argv0.offset(i + 1);
    78-    break;
    79-      }
    80-    }
    81-    usage(argv0);
    82-  }
    83-  return false;
    84-}
    85-
    86-}
    87-
    88-#define ZuCHECK(x, ...) ZuCheck(x, log_(__VA_ARGS__))
    89-
    90-#endif /* ZuTestUtil_HH */
    [11/37] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMGetIfAddrs.cc.o
    [12/37] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMGetNodeAddr.cc.o
    [13/37] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMHistogram.cc.o
    [14/37] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMIF.cc.o
    0
    008_openpgm_layout
    009_pgm_build_config
    010_pgm_interface_lookup
    index.md
    
    bool
    getAddrInfo (
        const char*               __restrict__ network,
        const struct AddrInfo* const __restrict__ hints,
        struct AddrInfo**           __restrict__ res,
        Error**               __restrict__ error
        )
    {
        struct AddrInfo* ai;
        const int family = hints ? hints->ai_family : AF_UNSPEC;
        Groups recv_list;
        Groups send_list;
    
        if (!(NULL != network)) return false;
        if (!(AF_UNSPEC == family || AF_INET == family || AF_INET6 == family)) return false;
        if (!(NULL != res)) return false;
    
        if (hints) {
            ZmqPGM_LOG_DEBUG
              ("pgm_getaddrinfo (network:%s%s%s hints: {family:%s} res:%p error:%p)",
                network ? "\"" : "", network ? network : "(null)", network ? "\"" : "",
                familyString (family),
                (const void*)res,
                (const void*)error);
        } else {
            ZmqPGM_LOG_DEBUG ("pgm_getaddrinfo (network:%s%s%s hints:%p res:%p error:%p)",
                network ? "\"" : "", network ? network : "(null)", network ? "\"" : "",
                (const void*)hints,
                (const void*)res,
                (const void*)error);
        }
    
        if (!network_parse (network, family, recv_list, send_list, error))
            return false;
        ai = new AddrInfo{};
        ai->recvGroups = ZuMv(recv_list);
        ai->sendGroups = ZuMv(send_list);
        *res = ai;
        return true;
    }
    
    void
    freeAddrInfo (
        struct AddrInfo*    res
        )
    {
        delete res;
    }
    
    /* eof */
    
    } // namespace Zmq::PGMImpl
    #define ZmqPGMIF_HH
    
    #include "ZmqPGMTypes.hh"
    
    namespace Zmq::PGMImpl {
    
    void printInterfaces (void);
    
    } // namespace Zmq::PGMImpl
    
    ✓ • 0ms

## Assistant

All eight `IndexTo*` and `Inet*` files are gone. I added rejection cases for invalid IPv4 and IPv6 prefixes, an IPv4 zone, and a mismatched group family. I’ll also run multicast delivery with default, named, numeric, and CIDR interface settings.

## Activity

    $ python3 - <<'PY'
        from pathlib import Path
        p=Path("zmq_pgm/README.md")
        s=p.read_text().replace('Specify a device name or local address before the semicolon. An empty\ninterface selects an active multicast-capable interface of the requested','''Before the semicolon, specify a device name, local address or CIDR subnet
        such as `192.0.2.0/24`. A subnet must identify one multicast-capable device.
        An IPv6 zone may be a device name or index, as in `[fe80::1%eth0]`.
        An empty interface selects an active multicast-capable interface of the requested''')
        p.write_text(s)
        p=Path('zmq_pgm/PROVENANCE.md')
        s=p.read_text().replace('host lookup. The table covers the sources still built.', '''host lookup. The interface parser uses `ZiIP::parse` for address literals,
        `ZuTokenizer` for CIDR and zone suffixes, and `Zu_atou` for numeric fields.
        The socket consumes the selected source address directly. The table covers
        the sources still built.''')
        p.write_text(s)
        PY
        tail -5 /tmp/pgm-zi-network.log; git diff --check; which ip; rg -n 'ZmqPGMInet|ZmqPGMIndexTo' zmq_pgm/PROVENANCE.md || true; git status --short | grep -E 'arc/zmq|ZmqPGM(Inet|IndexTo)'
    [20/37] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMMessages.cc.o
    [21/37] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMRecv.cc.o
    [22/37] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMReedSolomon.cc.o
    [23/37] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMReceiver.cc.o
    [24/37] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMSockaddr.cc.o
    /usr/sbin/ip
     M arc/zmq/index.md
     D zmq_pgm/src/ZmqPGMIndexToAddr.cc
     D zmq_pgm/src/ZmqPGMIndexToAddr_.hh
     D zmq_pgm/src/ZmqPGMIndexToName.cc
     D zmq_pgm/src/ZmqPGMIndexToName_.hh
     D zmq_pgm/src/ZmqPGMInetLnaOf.cc
     D zmq_pgm/src/ZmqPGMInetLnaOf_.hh
     D zmq_pgm/src/ZmqPGMInetNetwork.cc
     D zmq_pgm/src/ZmqPGMInetNetwork_.hh
    ?? arc/zmq/009_pgm_build_config/
    ?? arc/zmq/010_pgm_interface_lookup/
    ✓ • 13ms

## Activity

    $ export ZPROVE_JS="$PWD/deps/pnpm/zverify/pnpm-274853ba902d433fd557/node_modules/zprove/bin/zprove.js"; cmake --build build/mq --target zmq_pgm-unit-tests -j6 > /tmp/pgm-zi-network.log 2>&1; status=$?; tail -18 /tmp/pgm-zi-network.log; exit $status
    [20/37] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMMessages.cc.o
    [21/37] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMRecv.cc.o
    [22/37] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMReedSolomon.cc.o
    [23/37] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMReceiver.cc.o
    [24/37] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMSockaddr.cc.o
    [25/37] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMRx.cc.o
    [26/37] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMRxWindow.cc.o
    [27/37] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMSocket.cc.o
    [28/37] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMTimer.cc.o
    [29/37] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMSource.cc.o
    [30/37] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMTxWindow.cc.o
    [31/37] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMTx.cc.o
    [32/37] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMTSI.cc.o
    [33/37] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMVersion.cc.o
    [34/37] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMWsaError.cc.o
    [35/37] Linking CXX shared module zmq_pgm/src/libZmqPGM.so
    [36/37] Building CXX object zmq_pgm/test/CMakeFiles/ZmqPGMTest.dir/ZmqPGMTest.cc.o
    [37/37] Linking CXX executable bin/ZmqPGMTest
    ✓ • 38.63s

## Activity

    $ set -e
        cidr=$(ip -o -4 address show dev enp39s0 scope global | awk 'NR == 1 {print $4}')
        test -n "$cidr"
        for iface in '' enp39s0 "${cidr%/*}" "$cidr"; do
          ZMQ_NETWORK="$iface;239.192.42.1" ctest --test-dir build/mq -R '^zmq_pgm-unit$' --output-on-failure
        done
    Test project /home/ubuntu/src/z/build/mq
        Start 2: zmq_pgm-unit
    1/1 Test #2: zmq_pgm-unit .....................   Passed    0.14 sec
    
    100% tests passed, 0 tests failed out of 1
    
    Label Time Summary:
    zmq_pgm-unit    =   0.14 sec*proc (1 test)
    
    Total Test time (real) =   0.14 sec
    Test project /home/ubuntu/src/z/build/mq
        Start 2: zmq_pgm-unit
    1/1 Test #2: zmq_pgm-unit .....................   Passed    0.14 sec
    
    100% tests passed, 0 tests failed out of 1
    
    Label Time Summary:
    zmq_pgm-unit    =   0.14 sec*proc (1 test)
    
    Total Test time (real) =   0.14 sec
    Test project /home/ubuntu/src/z/build/mq
        Start 2: zmq_pgm-unit
    1/1 Test #2: zmq_pgm-unit .....................   Passed    0.14 sec
    
    100% tests passed, 0 tests failed out of 1
    
    Label Time Summary:
    zmq_pgm-unit    =   0.14 sec*proc (1 test)
    
    Total Test time (real) =   0.14 sec
    Test project /home/ubuntu/src/z/build/mq
        Start 2: zmq_pgm-unit
    1/1 Test #2: zmq_pgm-unit .....................   Passed    0.14 sec
    
    100% tests passed, 0 tests failed out of 1
    
    Label Time Summary:
    zmq_pgm-unit    =   0.14 sec*proc (1 test)
    
    Total Test time (real) =   0.14 sec
    ✓ • 434ms

## Activity

    $ tail -4 arc/zmq/index.md; ls arc/zmq | tail -5; rg -n 'ZmqPGMInet|ZmqPGMIndexTo' zmq_pgm/src zmq_pgm/PROVENANCE.md build/mq/build.ninja || true; git diff --check; git status --short | grep -E 'PGMIF|IndexTo|Inet|arc/zmq'
    - [007 · Hub cache-line alignment](007_hub_alignment/index.md) · 2026-12-22
    - [008 · OpenPGM source layout and licensing](008_openpgm_layout/index.md) · 2026-12-22
    - [009 · OpenPGM build configuration](009_pgm_build_config/index.md) · 2026-12-22
    - [010 · PGM memory and interface lookup](010_pgm_interface_lookup/index.md) · 2026-12-22
    007_hub_alignment
    008_openpgm_layout
    009_pgm_build_config
    010_pgm_interface_lookup
    index.md
     M arc/zmq/index.md
     M zmq_pgm/src/ZmqPGMIF.cc
     D zmq_pgm/src/ZmqPGMIndexToAddr.cc
     D zmq_pgm/src/ZmqPGMIndexToAddr_.hh
     D zmq_pgm/src/ZmqPGMIndexToName.cc
     D zmq_pgm/src/ZmqPGMIndexToName_.hh
     D zmq_pgm/src/ZmqPGMInetLnaOf.cc
     D zmq_pgm/src/ZmqPGMInetLnaOf_.hh
     D zmq_pgm/src/ZmqPGMInetNetwork.cc
     D zmq_pgm/src/ZmqPGMInetNetwork_.hh
    ?? arc/zmq/009_pgm_build_config/
    ?? arc/zmq/010_pgm_interface_lookup/
    ✓ • 0ms

## Activity

    $ mkdir -p arc/zmq/011_pgm_network_parsing
        cat > arc/zmq/011_pgm_network_parsing/index.md <<'EOF'
        # 011 · PGM network parsing
        
        Deleted the OpenPGM index-to-name, index-to-address, network and host
        portion helpers. The [interface parser](../../../zmq_pgm/src/ZmqPGMIF.cc)
        uses ZiIP for literals and hostnames, ZiIf for native device names and
        ZuTokenizer and Zu_atou for CIDR and IPv6 zones. An explicit prefix
        selects a subnet. A bare network address uses the interface mask.
        The [socket](../../../zmq_pgm/src/ZmqPGMSocket.cc) takes the selected
        address directly and rejects a family mismatch.
        
        The six Linux [unit cases](../../../zmq_pgm/test/ZmqPGMTest.cc) passed
        with the default interface, a device name, its IPv4 address and its CIDR
        selector. Invalid configuration coverage includes out-of-range IPv4 and
        IPv6 prefixes, a zone on IPv4 and mismatched group and source families.
        Live IPv6 multicast and interoperability with the independent peer were
        not exercised.
        EOF
        printf '%s\n' '- [011 · PGM network parsing](011_pgm_network_parsing/index.md) · 2026-12-22' >> arc/zmq/index.md
        git diff --check; tail -2 arc/zmq/index.md
    - [010 · PGM memory and interface lookup](010_pgm_interface_lookup/index.md) · 2026-12-22
    - [011 · PGM network parsing](011_pgm_network_parsing/index.md) · 2026-12-22
    ✓ • 0ms

## Assistant

Deleted all eight `ZmqPGMIndexTo*` and `ZmqPGMInet*` files.

Interface parsing now uses `ZiIP`, `ZiIf`, `ZuTokenizer` and `Zu_atou`. Socket initialization consumes the resolved address directly.

All six PGM tests passed with default, named, IPv4 and CIDR interface configurations. Live IPv6 multicast and independent-peer interoperability remain unverified.

## User

scrutinize `ZmqPGMProcessor_.hh` - why is memory prefetching needed?

## Assistant

I’ll trace the prefetch calls, check what data they target, and look for benchmarks that justify keeping them.

## Activity

    $ cat zmq_pgm/src/ZmqPGMProcessor_.hh; rg -ni 'prefetch|processor_\.hh' zmq_pgm/src; rg -in 'prefetch' arc/zmq zmq_pgm/{README,PROVENANCE}.md | head -32; git log -4 --oneline -- zmq_pgm/src/ZmqPGMProcessor_.hh; rg -in 'prefetch' docs/{cpp,framework,guidelines}.md; head -25 skills/audit/SKILL.md
    /* vim:ts=8:sts=4:sw=4:noai:noexpandtab
     *
     * Processor macros for cross-platform, cross-compiler froyo.
     *
     * Copyright (c) 2010 Miru Limited.
     *
     * This library is free software; you can redistribute it and/or
     * modify it under the terms of the GNU Lesser General Public
     * License as published by the Free Software Foundation; either
     * version 2.1 of the License, or (at your option) any later version.
     *
     * This library is distributed in the hope that it will be useful,
     * but WITHOUT ANY WARRANTY; without even the implied warranty of
     * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
     * Lesser General Public License for more details.
     *
     * You should have received a copy of the GNU Lesser General Public
     * License along with this library; if not, write to the Free Software
     * Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
     */
    
    #ifndef ZmqPGMProcessor__HH
    #define ZmqPGMProcessor__HH
    
    #if !defined (ZmqPGMFramework_Inside) && !defined (ZmqPGM_COMPILATION)
    #    error "Only <ZmqPGMFramework_.hh> can be included directly."
    #endif
    
    
    /* Memory prefetch */
    #if defined( __SUNPRO_C ) || defined( __SUNPRO_CC )
    #    include <sun_prefetch.h>
    
    #    define ZmqPGM_PREFETCH(addr)    sun_prefetch_read_many ((void*)addr)
    #    define ZmqPGM_PREFETCHW(addr)    sun_prefetch_write_many (addr)
    
    #elif defined(__GNUC__) && (__GNUC__ > 2) && defined(__OPTIMIZE__)
    
    #    define ZmqPGM_PREFETCH(addr)    __builtin_prefetch (addr, 0 /* read */, \
      0 /* no temporal locality */)
    #    define ZmqPGM_PREFETCHW(addr)    __builtin_prefetch (addr, 1 /* write */, \
      3 /* high temporal */)
    
    #else
    
    #    define ZmqPGM_PREFETCH(addr)    static_cast<void>(addr)
    #    define ZmqPGM_PREFETCHW(addr)    static_cast<void>(addr)
    
    #endif
    
    #endif /* ZmqPGMProcessor__HH */
    zmq_pgm/src/ZmqPGMChecksum.cc:62:/* 3DNow! - AMD's twist on MMX, abandoned except for PREFETCH & PREFETCHW. */
    zmq_pgm/src/ZmqPGMChecksum.cc:648: * TODO: TLB priming and prefetch with cache line size (128 bytes).
    zmq_pgm/src/ZmqPGMChecksum.cc:649: * TODO: 8-byte software versus 16-byte hardware prefetch.
    zmq_pgm/src/ZmqPGMChecksum.cc:1121:    ZmqPGM_PREFETCH (srcbuf);
    zmq_pgm/src/ZmqPGMChecksum.cc:1122:    ZmqPGM_PREFETCHW (dstbuf);
    zmq_pgm/src/ZmqPGMChecksum.cc:1427:    ZmqPGM_PREFETCH (srcbuf);
    zmq_pgm/src/ZmqPGMChecksum.cc:1428:    ZmqPGM_PREFETCHW (dstbuf);
    zmq_pgm/src/ZmqPGMProcessor_.hh:30:/* Memory prefetch */
    zmq_pgm/src/ZmqPGMProcessor_.hh:32:#    include <sun_prefetch.h>
    zmq_pgm/src/ZmqPGMProcessor_.hh:34:#    define ZmqPGM_PREFETCH(addr)    sun_prefetch_read_many ((void*)addr)
    zmq_pgm/src/ZmqPGMProcessor_.hh:35:#    define ZmqPGM_PREFETCHW(addr)    sun_prefetch_write_many (addr)
    zmq_pgm/src/ZmqPGMProcessor_.hh:39:#    define ZmqPGM_PREFETCH(addr)    __builtin_prefetch (addr, 0 /* read */, \
    zmq_pgm/src/ZmqPGMProcessor_.hh:41:#    define ZmqPGM_PREFETCHW(addr)    __builtin_prefetch (addr, 1 /* write */, \
    zmq_pgm/src/ZmqPGMProcessor_.hh:46:#    define ZmqPGM_PREFETCH(addr)    static_cast<void>(addr)
    zmq_pgm/src/ZmqPGMProcessor_.hh:47:#    define ZmqPGM_PREFETCHW(addr)    static_cast<void>(addr)
    zmq_pgm/src/ZmqPGMFramework_.hh:58:#include "ZmqPGMProcessor_.hh"
    arc/zmq/004_zmq_pgm/adoption.md:19:| `PGM_LIKELY`, `PGM_UNLIKELY`, `PGM_STATIC_ASSERT`, `PGM_GNUC_CACHELINE_ALIGNED`, `PGM_N_ELEMENTS`, `PGM_OFFSETOF`, `PGM_PASTE` and `PGM_GNUC_*` | `ZuLikely`, `ZuUnlikely`, `ZuAssert`, `ZuPP`, `alignas`, standard array extents and `offsetof` | Remove generic compiler and macro wrappers. Use existing Z attributes where appropriate. Use a constant array extent or a span length at the caller. Keep measured prefetch and CPU-specific checksum dispatch only where the shared facilities provide no equivalent. |
    arc/zmq/004_zmq_pgm/source-survey.md:27:| `cpu.c` | 5 | Use Zu primitives where equivalent. Retain CPU checks needed by the existing SIMD checksum dispatch. Delete private prefetch wrappers after converting users. |
    arc/zmq/004_zmq_pgm/source-survey.md:76:| `include/impl/cpu.h` | 5 | Use Zu primitives where equivalent. Retain CPU checks needed by the existing SIMD checksum dispatch. Delete private prefetch wrappers after converting users. |
    arc/zmq/004_zmq_pgm/source-survey.md:106:| `include/impl/processor.h` | 5 | Use Zu primitives where equivalent. Retain CPU checks needed by the existing SIMD checksum dispatch. Delete private prefetch wrappers after converting users. |
    arc/zmq/004_zmq_pgm/source-survey.md:661:- **Macros, values and globals.** `pgm_prefetch`, `pgm_prefetchw`
    arc/zmq/004_zmq_pgm/transcript.md:2088:      their `go.mod` files; prefetch modules if the test environment is offline.
    arc/zmq/004_zmq_pgm/transcript.md:13494:      macro: __PGM_IMPL_PROCESSOR_H__, pgm_prefetch, pgm_prefetchw
    arc/zmq/004_zmq_pgm/transcript.md:13788:    $ cat zu/src/ZuByteSwap.hh | sed -n '12,200p'; rg -n 'Zu(Min|Max|Abs|Pop|CLZ|CTZ|Likely|Unlikely|ArraySize|Cache|Prefetch|Clamp|Inline|Cmp)' zu/src/{ZuLib,ZuIntrin,ZuArray,ZuCmp,ZuNorm}.hh | head -85; sed -n '20,110p' zu/src/ZuFP.hh; sed -n '28,105p' zu/src/ZuHash.hh; rg -n 'put|write|read|load|offset|trunc' zu/src/ZuSpan.hh | head -32
    arc/zmq/004_zmq_pgm/transcript.md:14575:        rg -n 'popcount|clz\(|bswap|prefetch' zu/src/ZuIntrin.hh
    arc/zmq/004_zmq_pgm/transcript.md:17248:        | `PGM_LIKELY`, `PGM_UNLIKELY`, `PGM_STATIC_ASSERT`, `PGM_GNUC_CACHELINE_ALIGNED`, `PGM_N_ELEMENTS`, `PGM_OFFSETOF`, `PGM_PASTE` and `PGM_GNUC_*` | `ZuLikely`, `ZuUnlikely`, `ZuAssert`, `ZuPP`, `alignas`, standard array extents and `offsetof` | Remove generic compiler and macro wrappers. Use existing Z attributes where appropriate. Use a constant array extent or a span length at the caller. Keep measured prefetch and CPU-specific checksum dispatch only where the shared facilities provide no equivalent. |
    arc/zmq/004_zmq_pgm/transcript.md:17493:        group('cpu processor','5','Use Zu primitives where equivalent. Retain CPU checks needed by the existing SIMD checksum dispatch. Delete private prefetch wrappers after converting users.')
    9b89c7d7c [zmq_pgm] Flatten the OpenPGM port and retain its LGPL-2.1-or-later license
    ---
    name: audit
    description: Review Z C++ code for repository audit flags and repair demonstrated violations within the requested scope.
    ---
    
    # Audit flags and fixes
    
    Part of the repository guidance mapped in [AGENTS.md](../../AGENTS.md).
    
    ## Scope
    
    - Audit scope: unless a request explicitly narrows it, every audit against these
      flags covers all repository-owned C++ source directories in each in-scope
      module, including `src`, `test`, `util`, `itest`, `example`, `bench` and
      `interop` where present. Include module-specific source directories
      documented by the module, such as the [Zpkt backends](../../zpkt/GUIDELINES.md).
      Inspect both uses and declarations relevant to each flag.
    
    ## Repair procedure
    - Audit scope is not edit scope. For each repair, identify the requirement or
      observed failure, violated invariant, and owning component. Report unproven
      concerns; do not edit merely to clear a flag.
    - If a finding appears to require a new accessor, callback signature,
      parser structure, or external format, reduce the case before editing
      consumers. Use one fixture with the valid idiom and a nearby genuine
    ✓ • 0ms

## Activity

    $ sed -n '1089,1154p;1395,1463p' zmq_pgm/src/ZmqPGMChecksum.cc; rg -n 'copy|Copy|memcpy|checksumInit|__AVX|__SSE' zmq_pgm/src/ZmqPGMChecksum.cc | tail -70; rg -n '(csum|checksum|Checksum).*(Copy|copy|memcpy)' zmq_pgm/src -g '!ZmqPGMChecksum.cc'; rg -in 'prefetch' zu/src | head -15
            acc = ((acc & 0xff) << 8) | ((acc & 0xff00) >> 8);
        return (uint16_t)acc;
    }
    
    static
    uint16_t
    do_csumcpy_sse2 (
        const void* __restrict__ srcaddr,
        void* __restrict__         dstaddr,
        uint16_t         len,
        uint32_t         csum
        )
    {
        uint64_t acc;            /* fixed size for asm */
        const uint8_t*__restrict__ srcbuf;
        uint8_t*__restrict__ dstbuf;
        uint16_t remainder;        /* fixed size for endian swap */
        uint_fast16_t count2;
        uint_fast16_t count16;
        bool is_odd;
    
        acc = csum;
        srcbuf = (const uint8_t*__restrict__)srcaddr;
        dstbuf = (uint8_t*__restrict__)dstaddr;
        remainder = 0;
    
        if (ZuUnlikely(len == 0))
            return (uint16_t)acc;
    /* fill cache line with source buffer, invalidate destination buffer,
     * perversly for testing high temporal locality is better than no locality,
     * whilst in production no locality may be preferred depending on skb re-use.
     */
        ZmqPGM_PREFETCH (srcbuf);
        ZmqPGM_PREFETCHW (dstbuf);
    /* align first byte */
        is_odd = ((uintptr_t)srcbuf & 1);
        if (ZuUnlikely(is_odd)) {
            ((uint8_t*__restrict__)&remainder)[1] = *dstbuf++ = *srcbuf++;
            len--;
        }
    /* drain upto 14-bytes to align on 128-bit strides */
        count2 = (0x10 - ((uintptr_t)srcbuf & 0xf)) >> 1;
        while (len > 1 && count2--) {
            acc += ((uint16_t*__restrict__)dstbuf)[ 0 ] = ((const
              uint16_t*__restrict__)srcbuf)[ 0 ];
            srcbuf = &srcbuf[ 2 ];
            dstbuf = &dstbuf[ 2 ];
            len -= 2;
        }
    /* 128-bit, 16-byte stride */
        count16 = len >> 4;
        __m128i sum = _mm_setzero_si128();
        while (count16--) {
            __m128i tmp = _mm_load_si128((const
              __m128i*)srcbuf);            // load 128-bit blob
            __m128i lo = _mm_unpacklo_epi16 (tmp, _mm_setzero_si128());
            __m128i hi = _mm_unpackhi_epi16 (tmp, _mm_setzero_si128());
    
            sum = _mm_add_epi32 (sum, lo);
            sum = _mm_add_epi32 (sum, hi);
            _mm_storeu_si128((__m128i*)dstbuf, tmp);
            srcbuf = &srcbuf[ 16 ];
            dstbuf = &dstbuf[ 16 ];
        }
    
    // add all 32-bit components together
            acc = ((acc & 0xff) << 8) | ((acc & 0xff00) >> 8);
        return (uint16_t)acc;
    }
    
    static
    uint16_t
    do_csumcpy_avx2 (
        const void* __restrict__ srcaddr,
        void* __restrict__         dstaddr,
        uint16_t         len,
        uint32_t         csum
        )
    {
        uint64_t acc;            /* fixed size for asm */
        const uint8_t*__restrict__ srcbuf;
        uint8_t*__restrict__ dstbuf;
        uint16_t remainder;        /* fixed size for endian swap */
        uint_fast16_t count2;
        uint_fast16_t count32;
        bool is_odd;
    
        acc = csum;
        srcbuf = (const uint8_t*__restrict__)srcaddr;
        dstbuf = (uint8_t*__restrict__)dstaddr;
        remainder = 0;
    
        if (ZuUnlikely(len == 0))
            return (uint16_t)acc;
    /* fill cache line with source buffer, invalidate destination buffer,
     * perversly for testing high temporal locality is better than no locality,
     * whilst in production no locality may be preferred depending on skb re-use.
     */
        ZmqPGM_PREFETCH (srcbuf);
        ZmqPGM_PREFETCHW (dstbuf);
    /* align first byte */
        is_odd = ((uintptr_t)srcbuf & 1);
        if (ZuUnlikely(is_odd)) {
            ((uint8_t*__restrict__)&remainder)[1] = *dstbuf++ = *srcbuf++;
            len--;
        }
    /* drain upto 31-bytes to align on 256-bit strides */
        count2 = (0x20 - ((uintptr_t)srcbuf & 0x1f)) >> 1;
        while (len > 1 && count2--) {
            acc += ((uint16_t*__restrict__)dstbuf)[ 0 ] = ((const
              uint16_t*__restrict__)srcbuf)[ 0 ];
            srcbuf = &srcbuf[ 2 ];
            dstbuf = &dstbuf[ 2 ];
            len -= 2;
        }
    /* 256-bit, 32-byte stride */
        count32 = len >> 5;
        __m256i sum = _mm256_setzero_si256();
        while (count32--) {
            __m256i tmp = _mm256_load_si256((const
              __m256i*)srcbuf);            // load 128-bit blob
            __m256i lo = _mm256_unpacklo_epi16 (tmp, _mm256_setzero_si256());
            __m256i hi = _mm256_unpackhi_epi16 (tmp, _mm256_setzero_si256());
    
            sum = _mm256_add_epi32 (sum, lo);
            sum = _mm256_add_epi32 (sum, hi);
            _mm256_storeu_si256((__m256i*)dstbuf, tmp);
            srcbuf = &srcbuf[ 32 ];
            dstbuf = &dstbuf[ 32 ];
        }
    
    // add all 32-bit components together
        sum = _mm256_add_epi32 (sum, _mm256_srli_si256 (sum, 8));
        sum = _mm256_add_epi32 (sum, _mm256_srli_si256 (sum, 4));
    #ifndef _MSC_VER
    3: * PGM checksum and checksum-copy routines.
    6: * of chipset.    Counter to this memcpy() performance on Nehalem and newer
    8: * checksum-copy.
    20: * Copyright (c) 2006-2016 Miru Limited.
    32: * You should have received a copy of the GNU Lesser General Public
    65:#if defined(__SSE2__) || defined(_M_AMD64) || defined(_M_X64)
    69:#if defined(__SSE3__) || defined(_M_AMD64) || defined(_M_X64)
    74:#if defined(__SSE4_1__) || defined(_M_AMD64) || defined(_M_X64)
    82:#if defined(__AVX2__) || defined(_M_AMD64) || defined(_M_X64)
    136:/* Checksum and copy.  The theory being that cache locality benefits
    137: * calculation of the checksum whilst reading to copy.    The concern
    1017:#if defined(__SSE2__) || defined(_M_AMD64) || defined(_M_X64)
    1018:/* The __SSEn__ macros are not defined under MSVC.
    1182:#if defined(__SSE3__) || defined(_M_AMD64) || defined(_M_X64)
    1183:/* The __SSEn__ macros are not defined under MSVC.
    1252:#if defined(__SSE4_1__) || defined(_M_AMD64) || defined(_M_X64)
    1326:#if defined(__AVX2__) || defined(_M_AMD64) || defined(_M_X64)
    1509:do_csum_memcpy (
    1516:    memcpy (dstaddr, srcaddr, len);
    1521:checksumInit (const CPU* cpu)
    1523:#if defined(__AVX2__) || defined(_M_AMD64) || defined(_M_X64)
    1531:#if defined(__SSE4_1_) || defined(_M_AMD64) || defined(_M_X64)
    1539:#if defined(__SSE3__) || defined(_M_AMD64) || defined(_M_X64)
    1547:#if defined(__SSE2__) || defined(_M_AMD64) || defined(_M_X64)
    1564:/* defaults to 16-bit checksum and memcpy for SPARC. */
    1569:    do_csumcpy = do_csum_memcpy;
    1612:/* Calculate & copy a partial PGM checksum.
    1618:compatCsumPartialCopy (
    zmq_pgm/src/ZmqPGMChecksum_.hh:73:#    define csumPartialCopy       compatCsumPartialCopy
    zmq_pgm/src/ZmqPGMSource.cc:1095:    pending.unfolded_odata = csumPartialCopy (
    zmq_pgm/src/ZmqPGMSource.cc:1378:        auto part = csumPartialCopy(buf->cspan().data(), dst + offset, uint16_t(bytes),
    zmq_pgm/src/ZmqPGMSource.cc:1501:/* checksum & copy */
    ✓ • 0ms

## Activity

    $ sed -n '1519,1563p;1612,1648p' zmq_pgm/src/ZmqPGMChecksum.cc; sed -n '1079,1104p;1363,1388p' zmq_pgm/src/ZmqPGMSource.cc; sed -n '53,78p' zmq_pgm/src/ZmqPGMChecksum_.hh; rg -n 'prefetch' arc/zmq/004_zmq_pgm -g '!transcript.md' | wc -l
    
    void
    checksumInit (const CPU* cpu)
    {
    #if defined(__AVX2__) || defined(_M_AMD64) || defined(_M_X64)
        if (cpu->has_avx2) {
            ZmqPGM_MINOR ("Using AVX2 instructions for checksum.");
            do_csum = do_csum_avx2;
            do_csumcpy = do_csumcpy_avx2;
            return;
        }
    #endif
    #if defined(__SSE4_1_) || defined(_M_AMD64) || defined(_M_X64)
        if (cpu->has_sse41) {
            ZmqPGM_MINOR ("Using SSE4.1 instructions for checksum.");
            do_csum = do_csum_sse41;
            do_csumcpy = do_csumcpy_sse2;
            return;
        }
    #endif
    #if defined(__SSE3__) || defined(_M_AMD64) || defined(_M_X64)
        if (cpu->has_sse3) {
            ZmqPGM_MINOR ("Using SSE3 instructions for checksum.");
            do_csum = do_csum_sse3;
            do_csumcpy = do_csumcpy_sse2;
            return;
        }
    #endif
    #if defined(__SSE2__) || defined(_M_AMD64) || defined(_M_X64)
        if (cpu->has_sse2) {
            ZmqPGM_MINOR ("Using SSE2 instructions for checksum.");
            do_csum = do_csum_sse2;
            do_csumcpy = do_csumcpy_sse2;
            return;
        }
    #endif
    #if defined(__MMX__)
        if (cpu->has_mmx) {
            ZmqPGM_MINOR ("Using MMX instructions for checksum.");
            do_csum = do_csum_mmx;
            do_csumcpy = do_csumcpy_mmx;
            return;
        }
    #endif
    
    /* Calculate & copy a partial PGM checksum.
     *
     * Optimum performance when src & dst are on same alignment.
     */
    
    uint32_t
    compatCsumPartialCopy (
        const void* __restrict__ src,
        void*        __restrict__ dst,
        uint16_t         len,
        uint32_t         csum
        )
    {
    /* pre-conditions */
        ZmAssert(NULL != src);
        ZmAssert(NULL != dst);
    
        return do_csumcpy (src, dst, len, csum);
    }
    
    /* Fold 32 bit checksum accumulator into 16 bit final value.
     */
    
    uint16_t
    csumFold (
        uint32_t    csum
        )
    {
        csum  = (csum >> 16) + (csum & 0xffff);
        csum += (csum >> 16);
    
    /* handle special case of no checksum */
        return (uint16_t)(csum == 0xffff ? csum : ~csum);
    }
    
    /* Add together two unfolded checksum accumulators
     */
                                opt_pgmcc_data_len);
            opt_header = (struct OptHeader*)(opt_len + 1);
            opt_header->opt_type    = Option::PGMCCData | ZmqPGM_OPT_END;
            opt_header->opt_length    = sizeof (struct OptHeader) +
                            opt_pgmcc_data_len;
            pgmcc_data  = (struct OptPgmccData *)(opt_header + 1);
            pgmcc_data->opt_reserved = 0;
            pgmcc_data->opt_tstamp = (uint32_t)ZmqPGM_TO_MSECS (pending.skb->tstamp);
    /* acker nla */
            sockaddrToNla ((struct sockaddr*)&acker_nla, (char*)&pgmcc_data->opt_nla_afi);
            data = (char*)opt_header + opt_header->opt_length;
        }
        {
        const size_t   headerLen        = (char*)data - (char*)pending.skb->pgmHeader;
        const uint32_t unfolded_header = csumPartial (
            pending.skb->pgmHeader, (uint16_t)headerLen, 0);
        pending.unfolded_odata = csumPartialCopy (
            tsdu, data, (uint16_t)tsdu_length, 0);
        pending.skb->pgmHeader->checksum = csumFold (csumBlockAdd (
            unfolded_header, pending.unfolded_odata, (uint16_t)headerLen));
        }
    
    /* add to transmit window, skb::data set to payload */
        txw_spinlock.lock();
        pending.skb->set_unfolded_checksum(pending.unfolded_odata);
        pending.skb = window->add(pending.skb);
        source_mutex.unlock();
        lock.readunlock();
        return status;
    }
    
    // Consume only the spans used to construct the next retained packet.
    uint32_t Socket::copyPublication(Zi::IOQueue &buffers, void *dst_, unsigned length)
    {
        auto dst = static_cast<uint8_t*>(dst_);
        unsigned offset = 0;
        uint32_t sum = 0;
        while (offset < length) {
            auto buf = buffers.headPtr();
            ZmAssert(buf);
            unsigned bytes = std::min(length - offset, buf->length);
            auto part = csumPartialCopy(buf->cspan().data(), dst + offset, uint16_t(bytes),
              0);
            sum = offset ? csumBlockAdd(sum, part, uint16_t(offset)) : part;
            offset += bytes;
            if (bytes == buf->length) buffers.shift();
            else buf->advance(bytes);
        }
        return sum;
    }
    
    int
    #elif defined( __sparc__ ) || defined( __sparc ) || defined( __sparcv9 )
    static inline uint32_t add32_with_carry (uint32_t a, uint32_t b)
    {
        __asm__ ( "addcc %2, %0, %0 \n\t"
              "addx %0, %%g0, %0"
            : "=r" (a)            /* output operands */
            : "0" (a), "r" (b)        /* input operands */
            : "cc");            /* list of clobbered registers */
        return a;
    }
    #else
    static inline uint32_t add32_with_carry (uint32_t a, uint32_t b)
    {
        a += b;
        a  = (a >> 16) + (a & 0xffff);
        return a;
    }
    #endif
    
    #    define csumPartial            compatCsumPartial
    #    define csumPartialCopy       compatCsumPartialCopy
    
    } // namespace Zmq::PGMImpl
    
    #endif /* ZmqPGMChecksum__HH */
    5
    ✓ • 0ms

## Assistant

**It isn’t needed for correctness, and I found no measured justification for retaining it.**

`ZmqPGMProcessor_.hh` exists solely to define two inherited OpenPGM prefetch macros. Their only callers are the [SSE2](zmq_pgm/src/ZmqPGMChecksum.cc#L1121) and [AVX2](zmq_pgm/src/ZmqPGMChecksum.cc#L1427) checksum-copy routines.

Both issue hints for the first source and destination cache lines immediately before accessing them.

- There is very little lead time to hide cache-miss latency.
- Both loops traverse contiguous memory, which hardware prefetchers already handle well.
- The source and destination cache-locality assumptions are unverified for Z’s buffer lifecycle.
- Neither routine prefetches ahead within its loop.

The [original adoption plan](arc/zmq/004_zmq_pgm/adoption.md#L19) explicitly called for retaining only measured prefetch optimizations.

**Recommendation:** delete `ZmqPGMProcessor_.hh`, its framework include, all four prefetch calls and their associated comments. Retain the SIMD checksum implementations pending separate performance evaluation.

## User

deletge it

## Assistant

I’ll remove the prefetch header, its include, and the four hints, then rebuild and run the PGM tests.

## User

delete it

## Activity

    $ rg -in 'prefetch|ZmqPGMProcessor|processor\.h' zmq_pgm/src zmq_pgm/PROVENANCE.md; rg -B5 -A2 'ZmqPGM_PREFETCH \(' zmq_pgm/src/ZmqPGMChecksum.cc; tail -4 arc/zmq/index.md; ps -C ninja -o args= | head; git status --short | grep -E 'Processor|Checksum|Framework_|PROVENANCE'
    zmq_pgm/PROVENANCE.md:85:| `include/impl/processor.h` | `ZmqPGMProcessor_.hh` |
    zmq_pgm/src/ZmqPGMFramework_.hh:58:#include "ZmqPGMProcessor_.hh"
    zmq_pgm/src/ZmqPGMProcessor_.hh:22:#ifndef ZmqPGMProcessor__HH
    zmq_pgm/src/ZmqPGMProcessor_.hh:23:#define ZmqPGMProcessor__HH
    zmq_pgm/src/ZmqPGMProcessor_.hh:30:/* Memory prefetch */
    zmq_pgm/src/ZmqPGMProcessor_.hh:32:#    include <sun_prefetch.h>
    zmq_pgm/src/ZmqPGMProcessor_.hh:34:#    define ZmqPGM_PREFETCH(addr)    sun_prefetch_read_many ((void*)addr)
    zmq_pgm/src/ZmqPGMProcessor_.hh:35:#    define ZmqPGM_PREFETCHW(addr)    sun_prefetch_write_many (addr)
    zmq_pgm/src/ZmqPGMProcessor_.hh:39:#    define ZmqPGM_PREFETCH(addr)    __builtin_prefetch (addr, 0 /* read */, \
    zmq_pgm/src/ZmqPGMProcessor_.hh:41:#    define ZmqPGM_PREFETCHW(addr)    __builtin_prefetch (addr, 1 /* write */, \
    zmq_pgm/src/ZmqPGMProcessor_.hh:46:#    define ZmqPGM_PREFETCH(addr)    static_cast<void>(addr)
    zmq_pgm/src/ZmqPGMProcessor_.hh:47:#    define ZmqPGM_PREFETCHW(addr)    static_cast<void>(addr)
    zmq_pgm/src/ZmqPGMProcessor_.hh:51:#endif /* ZmqPGMProcessor__HH */
    zmq_pgm/src/ZmqPGMChecksum.cc:62:/* 3DNow! - AMD's twist on MMX, abandoned except for PREFETCH & PREFETCHW. */
    zmq_pgm/src/ZmqPGMChecksum.cc:648: * TODO: TLB priming and prefetch with cache line size (128 bytes).
    zmq_pgm/src/ZmqPGMChecksum.cc:649: * TODO: 8-byte software versus 16-byte hardware prefetch.
    zmq_pgm/src/ZmqPGMChecksum.cc:1121:    ZmqPGM_PREFETCH (srcbuf);
    zmq_pgm/src/ZmqPGMChecksum.cc:1122:    ZmqPGM_PREFETCHW (dstbuf);
    zmq_pgm/src/ZmqPGMChecksum.cc:1427:    ZmqPGM_PREFETCH (srcbuf);
    zmq_pgm/src/ZmqPGMChecksum.cc:1428:    ZmqPGM_PREFETCHW (dstbuf);
            return (uint16_t)acc;
    /* fill cache line with source buffer, invalidate destination buffer,
     * perversly for testing high temporal locality is better than no locality,
     * whilst in production no locality may be preferred depending on skb re-use.
     */
        ZmqPGM_PREFETCH (srcbuf);
        ZmqPGM_PREFETCHW (dstbuf);
    /* align first byte */
    --
            return (uint16_t)acc;
    /* fill cache line with source buffer, invalidate destination buffer,
     * perversly for testing high temporal locality is better than no locality,
     * whilst in production no locality may be preferred depending on skb re-use.
     */
        ZmqPGM_PREFETCH (srcbuf);
        ZmqPGM_PREFETCHW (dstbuf);
    /* align first byte */
    - [008 · OpenPGM source layout and licensing](008_openpgm_layout/index.md) · 2026-12-22
    - [009 · OpenPGM build configuration](009_pgm_build_config/index.md) · 2026-12-22
    - [010 · PGM memory and interface lookup](010_pgm_interface_lookup/index.md) · 2026-12-22
    - [011 · PGM network parsing](011_pgm_network_parsing/index.md) · 2026-12-22
     M zmq_pgm/PROVENANCE.md
     M zmq_pgm/src/ZmqPGMChecksum.cc
     M zmq_pgm/src/ZmqPGMFramework_.hh
    ✓ • 2ms

## Activity

    $ sed -n '54,71p;639,656p' zmq_pgm/src/ZmqPGMChecksum.cc; grep -E 'CMAKE_BUILD_TYPE:|Z_TEST_MODULES' build/mq/CMakeCache.txt
    static uint16_t do_csum_64bit (const void*, uint16_t, uint32_t) ;
    #if defined(__amd64) || defined(__x86_64__)
    static uint16_t do_csum_vector (const void*, uint16_t, uint32_t) ;
    #endif
    /* MMX - First generation SIMD instructions, MMX registers are shared with x87 FPU. */
    #if defined(__MMX__)
    static uint16_t do_csum_mmx (const void*, uint16_t, uint32_t) ;
    #endif
    /* 3DNow! - AMD's twist on MMX, abandoned except for PREFETCH & PREFETCHW. */
    /* SSE - Integer math support only extends the set of 64-bit operations. */
    /* SSE2 - Adds integer instructions on __m128 types. */
    #if defined(__SSE2__) || defined(_M_AMD64) || defined(_M_X64)
    static uint16_t do_csum_sse2 (const void*, uint16_t, uint32_t) ;
    #endif
    /* SSE3 - Adds unalighed load instruction LDDQU (_mm_lddqu_si128), but no store. */
    #if defined(__SSE3__) || defined(_M_AMD64) || defined(_M_X64)
    static uint16_t do_csum_sse3 (const void*, uint16_t, uint32_t) ;
    #endif
        if (ZuUnlikely(is_odd))
            acc = ((acc & 0xff) << 8) | ((acc & 0xff00) >> 8);
        return (uint16_t)acc;
    }
    
    #if defined(__amd64) || defined(__x86_64__)
    /* SIMD instructions unique to AMD/Intel 64-bit, so always little endian.  Any compiler but MSVC
     * 64-bit.
     *
     * TODO: TLB priming and prefetch with cache line size (128 bytes).
     * TODO: 8-byte software versus 16-byte hardware prefetch.
     */
    
    static
    uint16_t
    do_csum_vector (
        const void*    addr,
        uint16_t    len,
    CMAKE_BUILD_TYPE:STRING=Debug
    Z_TEST_MODULES:STRING=mq;mq_pgm;i
    ✓ • 0ms

## Activity

    $ git diff --check; rg -in 'prefetch|ZmqPGMProcessor' zmq_pgm/src zmq_pgm/PROVENANCE.md || true; git diff -- zmq_pgm/src/ZmqPGMChecksum.cc | head -85; tail -4 /tmp/pgm-no-prefetch.log; ninja -C build/mq -t commands zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMChecksum.cc.o | grep ' -c .*ZmqPGMChecksum.cc$' | tail -1 | cut -c1-1200
    diff --git a/zmq_pgm/src/ZmqPGMChecksum.cc b/zmq_pgm/src/ZmqPGMChecksum.cc
    index edf40ca33..d488cac4b 100644
    --- a/zmq_pgm/src/ZmqPGMChecksum.cc
    +++ b/zmq_pgm/src/ZmqPGMChecksum.cc
    @@ -34,9 +34,6 @@
      * Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
      */
    
    -#ifdef ZmqPGM_HAVE_CONFIG
    -#    include <ZmqPGMConfig.hh>
    -#endif
     #include "ZmqPGMFramework_.hh"
    
     #ifdef _MSC_VER
    @@ -62,7 +59,6 @@ static uint16_t do_csum_vector (const void*, uint16_t, uint32_t) ;
     #if defined(__MMX__)
     static uint16_t do_csum_mmx (const void*, uint16_t, uint32_t) ;
     #endif
    -/* 3DNow! - AMD's twist on MMX, abandoned except for PREFETCH & PREFETCHW. */
     /* SSE - Integer math support only extends the set of 64-bit operations. */
     /* SSE2 - Adds integer instructions on __m128 types. */
     #if defined(__SSE2__) || defined(_M_AMD64) || defined(_M_X64)
    @@ -647,9 +643,6 @@ do_csumcpy_64bit (
     #if defined(__amd64) || defined(__x86_64__)
     /* SIMD instructions unique to AMD/Intel 64-bit, so always little endian.  Any compiler but MSVC
      * 64-bit.
    - *
    - * TODO: TLB priming and prefetch with cache line size (128 bytes).
    - * TODO: 8-byte software versus 16-byte hardware prefetch.
      */
    
     static
    @@ -1117,12 +1110,6 @@ do_csumcpy_sse2 (
    
         if (ZuUnlikely(len == 0))
             return (uint16_t)acc;
    -/* fill cache line with source buffer, invalidate destination buffer,
    - * perversly for testing high temporal locality is better than no locality,
    - * whilst in production no locality may be preferred depending on skb re-use.
    - */
    -    ZmqPGM_PREFETCH (srcbuf);
    -    ZmqPGM_PREFETCHW (dstbuf);
     /* align first byte */
         is_odd = ((uintptr_t)srcbuf & 1);
         if (ZuUnlikely(is_odd)) {
    @@ -1423,12 +1410,6 @@ do_csumcpy_avx2 (
    
         if (ZuUnlikely(len == 0))
             return (uint16_t)acc;
    -/* fill cache line with source buffer, invalidate destination buffer,
    - * perversly for testing high temporal locality is better than no locality,
    - * whilst in production no locality may be preferred depending on skb re-use.
    - */
    -    ZmqPGM_PREFETCH (srcbuf);
    -    ZmqPGM_PREFETCHW (dstbuf);
     /* align first byte */
         is_odd = ((uintptr_t)srcbuf & 1);
         if (ZuUnlikely(is_odd)) {
    @@ -1525,7 +1506,7 @@ checksumInit (const CPU* cpu)
     {
     #if defined(__AVX2__) || defined(_M_AMD64) || defined(_M_X64)
         if (cpu->has_avx2) {
    -        ZmqPGM_MINOR (ZmqPGM_TR("Using AVX2 instructions for checksum."));
    +        ZmqPGM_MINOR ("Using AVX2 instructions for checksum.");
             do_csum = do_csum_avx2;
             do_csumcpy = do_csumcpy_avx2;
             return;
    @@ -1533,7 +1514,7 @@ checksumInit (const CPU* cpu)
     #endif
     #if defined(__SSE4_1_) || defined(_M_AMD64) || defined(_M_X64)
         if (cpu->has_sse41) {
    -        ZmqPGM_MINOR (ZmqPGM_TR("Using SSE4.1 instructions for checksum."));
    +        ZmqPGM_MINOR ("Using SSE4.1 instructions for checksum.");
             do_csum = do_csum_sse41;
             do_csumcpy = do_csumcpy_sse2;
             return;
    @@ -1541,7 +1522,7 @@ checksumInit (const CPU* cpu)
     #endif
     #if defined(__SSE3__) || defined(_M_AMD64) || defined(_M_X64)
         if (cpu->has_sse3) {
    -        ZmqPGM_MINOR (ZmqPGM_TR("Using SSE3 instructions for checksum."));
    +        ZmqPGM_MINOR ("Using SSE3 instructions for checksum.");
             do_csum = do_csum_sse3;
             do_csumcpy = do_csumcpy_sse2;
             return;
    ninja: warning: premature end of file; recovering
    [1/36] Building CXX object zi/src/CMakeFiles/Zi.dir/ZiIf.cc.o
    [2/36] Linking CXX shared library zi/src/libZi-0.1.0.so
    [3/36] Linking CXX shared library zmq/src/libZmq-0.1.0.so
    /usr/bin/clang++ -DSTRERROR_R_CHAR_P -DUSE_GALOIS_MUL_LUT -DZDEBUG -DZmqPGM_EXPORTS -D_GNU_SOURCE -D_REENTRANT -I/home/ubuntu/src/z/build/mq/include -I/home/ubuntu/src/z/build/mq/include/zof -g -std=gnu++23 -fPIC -fvisibility=hidden -Wall -Wno-parentheses -Wno-sign-compare -Wno-unused-function -Wno-empty-body -Wno-misleading-indentation -fno-math-errno -fno-trapping-math -fno-rounding-math -Wno-invalid-offsetof -fconstexpr-steps=10000000 -Wno-unused-private-field -Wno-deprecated-enum-enum-conversion -Wno-deprecated-enum-compare -Wno-deprecated-anon-enum-enum-conversion -Wno-defaulted-function-deleted -Wno-unknown-warning-option -Wno-ignored-optimization-argument -Wno-int-in-bool-context -Wno-varargs -Wno-unneeded-internal-declaration -ftemplate-backtrace-limit=0 -march=x86-64 -D__x86_64__ -MD -MT zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMChecksum.cc.o -MF zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMChecksum.cc.o.d -o zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMChecksum.cc.o -c /home/ubuntu/src/z/zmq_pgm/src/ZmqPGMChecksum.cc
    ✓ • 101ms

## Activity

    $ tail -6 /tmp/pgm-no-prefetch.log; tail -3 arc/zmq/index.md; ls arc/zmq | tail -5; git status --short | grep 'Processor'
    [6/36] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMChecksum.cc.o
    [7/36] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMError.cc.o
    [8/36] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMGSI.cc.o
    [9/36] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGM.cc.o
    [10/36] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMGetIfAddrs.cc.o
    [11/36] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMGaloisTables.cc.o
    - [009 · OpenPGM build configuration](009_pgm_build_config/index.md) · 2026-12-22
    - [010 · PGM memory and interface lookup](010_pgm_interface_lookup/index.md) · 2026-12-22
    - [011 · PGM network parsing](011_pgm_network_parsing/index.md) · 2026-12-22
    008_openpgm_layout
    009_pgm_build_config
    010_pgm_interface_lookup
    011_pgm_network_parsing
    index.md
     D zmq_pgm/src/ZmqPGMProcessor_.hh
    ✓ • 65ms

## Activity

    $ python3 - <<'PY'
        import subprocess,shlex,re,tempfile
        cmd = subprocess.check_output(['ninja','-C','build/mq','-t','commands','zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMChecksum.cc.o'],text=True).splitlines()[-1]
        args=shlex.split(cmd)
        with tempfile.TemporaryDirectory() as d:
         for isa in ('-msse2','-mavx2'):
          obj=d+'/checksum.o'
          subprocess.run([a for a in args[:args.index('-MD')] if a not in ('-DZDEBUG','-g')]+['-O3',isa,'-c',args[-1],'-o',obj],check=True)
          asm=subprocess.check_output(['objdump','-dC',obj],text=True)
          assert not re.search(r'\bprefetch\w*\b',asm)
          print(isa,sorted(set(re.findall(r'do_csumcpy_(sse2|avx2)',asm))), 'no prefetch instructions')
        PY
    -msse2 ['sse2'] no prefetch instructions
    -mavx2 ['avx2', 'sse2'] no prefetch instructions
    ✓ • 22.56s

## Activity

    $ tail -3 /tmp/pgm-no-prefetch.log
    [17/36] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMPacketTest.cc.o
    [18/36] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMRateControl.cc.o
    [19/36] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMPacketParse.cc.o
    ✓ • 0ms

## Assistant

The header and all four hints are gone. I compiled the checksum code with `-O3` for SSE2 and AVX2 and checked the disassembly. Both SIMD routines remain, and neither build contains prefetch instructions.

## Activity

    $ python3 - <<'PY'
        from pathlib import Path
        src = Path("zmq_pgm/src")
        p = src / "ZmqPGMChecksum.cc"
        s = p.read_text()
        block = """/* fill cache line with source buffer, invalidate destination buffer,
         * perversly for testing high temporal locality is better than no locality,
         * whilst in production no locality may be preferred depending on skb re-use.
         */
        	ZmqPGM_PREFETCH (srcbuf);
        	ZmqPGM_PREFETCHW (dstbuf);
        """
        assert s.count(block) == 2
        s = s.replace(block, '').replace(""" *
         * TODO: TLB priming and prefetch with cache line size (128 bytes).
         * TODO: 8-byte software versus 16-byte hardware prefetch.
        """, '').replace("/* 3DNow! - AMD's twist on MMX, abandoned except for PREFETCH & PREFETCHW. */\n", '')
        p.write_text(s)
        for p in (src/'ZmqPGMFramework_.hh',src.parent/'PROVENANCE.md'):
         p.write_text(''.join(line for line in p.read_text().splitlines(True) if 'ZmqPGMProcessor_.hh' not in line))
        (src/'ZmqPGMProcessor_.hh').unlink()
        PY
        export ZPROVE_JS="$PWD/deps/pnpm/zverify/pnpm-274853ba902d433fd557/node_modules/zprove/bin/zprove.js"; cmake --build build/mq --target zmq_pgm-unit-tests -j6 > /tmp/pgm-no-prefetch.log 2>&1; status=$?; tail -18 /tmp/pgm-no-prefetch.log; exit $status
    [19/36] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMPacketParse.cc.o
    [20/36] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMReedSolomon.cc.o
    [21/36] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMRecv.cc.o
    [22/36] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMReceiver.cc.o
    [23/36] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMRxWindow.cc.o
    [24/36] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMSockaddr.cc.o
    [25/36] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMRx.cc.o
    [26/36] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMSocket.cc.o
    [27/36] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMTSI.cc.o
    [28/36] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMSource.cc.o
    [29/36] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMTxWindow.cc.o
    [30/36] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMTimer.cc.o
    [31/36] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMTx.cc.o
    [32/36] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMVersion.cc.o
    [33/36] Building CXX object zmq_pgm/src/CMakeFiles/ZmqPGM.dir/ZmqPGMWsaError.cc.o
    [34/36] Linking CXX shared module zmq_pgm/src/libZmqPGM.so
    [35/36] Building CXX object zmq_pgm/test/CMakeFiles/ZmqPGMTest.dir/ZmqPGMTest.cc.o
    [36/36] Linking CXX executable bin/ZmqPGMTest
    ✓ • 1m 02s

## Activity

    $ ctest --test-dir build/mq -R '^zmq_pgm-unit$' --output-on-failure
    Test project /home/ubuntu/src/z/build/mq
        Start 2: zmq_pgm-unit
    1/1 Test #2: zmq_pgm-unit .....................   Passed    0.21 sec
    
    100% tests passed, 0 tests failed out of 1
    
    Label Time Summary:
    zmq_pgm-unit    =   0.21 sec*proc (1 test)
    
    Total Test time (real) =   0.22 sec
    ✓ • 83ms

## Activity

    $ python3 - <<'PY'
        from pathlib import Path
        root=Path('arc/zmq')
        n=max(int(p.name[:3]) for p in root.glob('[0-9][0-9][0-9]_*'))+1
        d=root/f'{n:03}_pgm_prefetch'
        d.mkdir()
        (d/'index.md').write_text(f'''# {n:03} · PGM checksum prefetch removal
        
        Removed the private processor header and both pairs of prefetch hints from
        the [checksum-copy routines](../../../zmq_pgm/src/ZmqPGMChecksum.cc).
        The hints targeted the first bytes immediately before use. The archive
        contained no measurements supporting them.
        
        The Linux PGM unit suite passed. Clang compiled the checksum source at
        `-O3` for SSE2 and AVX2. Disassembly confirmed the SIMD routines remained
        and neither object contained prefetch instructions. Performance was not
        benchmarked.
        ''')
        with (root/'index.md').open('a') as f:
         f.write(f'- [{n:03} · PGM checksum prefetch removal]({d.name}/index.md) · 2026-12-22\n')
        PY
        git diff --check; tail -2 arc/zmq/index.md; rg -i 'prefetch|ZmqPGMProcessor' zmq_pgm/src zmq_pgm/PROVENANCE.md || true
    - [011 · PGM network parsing](011_pgm_network_parsing/index.md) · 2026-12-22
    - [012 · PGM checksum prefetch removal](012_pgm_prefetch/index.md) · 2026-12-22
    ✓ • 0ms

## Assistant

Deleted `ZmqPGMProcessor_.hh`, its include, all four prefetch calls, and associated comments.

The SIMD checksum implementations remain intact. PGM tests passed, and optimized SSE2 and AVX2 builds contain no prefetch instructions. Performance was not benchmarked.
