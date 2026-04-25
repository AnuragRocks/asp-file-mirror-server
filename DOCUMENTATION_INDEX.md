# Complete W26 Load-Balanced File Search System - Documentation Index

## 📖 Documentation Files Created

This package contains **3 comprehensive documentation files** explaining every aspect of your load-balanced file search system:

### **1. WORKFLOW_EXPLANATION.md**
✅ **Read this first for understanding the overall system**

**Contents:**
- System architecture diagram
- Complete connection workflow (5 phases)
- Load balancing algorithm
- Server-side command processing flow
- Global variables & their purposes
- File-based variables (persistent storage)
- Sequence diagrams for different scenarios
- File locking mechanism
- File tree walking (nftw) process
- Command processing flow summary
- Key design decisions

**Best for:** Understanding HOW the system works together

---

### **2. FUNCTION_REFERENCE.md**
✅ **Read this to understand each individual function**

**Contents:**
- CLIENT SIDE FUNCTIONS:
  - main()
  - validateCommandSyntax()
  - trimWhitespaceFromInputString()
  - parseIntegerFromString()
  - parseLongIntegerFromString()
  - isValidDateFormat()
  - receiveAndHandleServerResponse()
  - createProjectDirectoryIfNotExists()

- SERVER SIDE FUNCTIONS:
  - main()
  - acquireGlobalConnectionNumber()
  - determineWhichServerShouldHandleConnection()
  - resetSharedConnectionCounterForFreshStart()
  - initSharedCounterPath()
  - crequest()
  - handleDirlist* (Alphabetical & By Time)
  - handleFileNameSearch()
  - fileTreeWalkCallback* (4 different types)
  - handleFileSizeRangeSearch()
  - handleFileTypeExtensionSearch()
  - handleFilesCreatedBeforeDate()
  - handleFilesCreatedAfterDate()
  - formatFilePermissionsAsString()
  - trimWhitespaceFromString()

- Function call chains showing execution sequences
- Summary table of all functions

**Best for:** Understanding WHAT each function does and WHY

---

### **3. DATA_STRUCTURES_AND_FILES.md**
✅ **Read this to understand data storage & formats**

**Contents:**
- All data structures:
  - DirectoryEntryWithTimestamp
  - struct sockaddr_in
  - struct stat
  - struct flock
  - struct tm
  - struct dirent
  - struct FTW

- File formats & storage:
  - Shared counter file (~/.w26_connection_counter.txt)
  - Temporary tar list file
  - Temporary tar archive
  - Client project directory
  - Network message formats (4 types)

- Global variable lifecycle
- Memory layout examples
- Data flow examples

**Best for:** Understanding WHERE data is stored and HOW it's formatted

---

## 🎯 Quick Navigation Guide

### **If you want to understand:**

| Question | Document | Section |
|----------|----------|---------|
| "How do clients connect?" | WORKFLOW | PHASE 1-3 |
| "What is load balancing?" | WORKFLOW | Phase 3, Load Balancing |
| "How does redirecting work?" | WORKFLOW | Scenario 2, Phase 4 |
| "What does main() do?" | FUNCTION_REFERENCE | main() function |
| "How does file searching work?" | WORKFLOW | Command Processing, PHASE 5 |
| "What is the counter file?" | DATA_STRUCTURES | Shared Counter File section |
| "How are search results sent?" | DATA_STRUCTURES | Network Message Formats |
| "What variables are global?" | WORKFLOW | Global Variables section |
| "What functions are called for fn?" | FUNCTION_REFERENCE | Function Call Chains |
| "What is nftw()?" | WORKFLOW | File Tree Walking section |
| "How does fcntl() locking work?" | WORKFLOW | File Locking Mechanism |
| "What's inside DirectoryEntryWithTimestamp?" | DATA_STRUCTURES | Data Structures, Item 1 |

---

## 📊 System Overview at a Glance

```
┌─────────────────────────────────────────────────────────────┐
│ CLIENT SIDE                                                 │
│ ┌──────────────────────────────────────────────────────┐   │
│ │ main()                                               │   │
│ │ → validateCommandSyntax()                            │   │
│ │ → send() to server                                   │   │
│ │ → receiveAndHandleServerResponse()                   │   │
│ │   ├─ REDIRECT: Auto-reconnect                        │   │
│ │   ├─ FILESIZE: Download & extract tar               │   │
│ │   └─ TEXT: Print response                            │   │
│ └──────────────────────────────────────────────────────┘   │
└─────────────────────────────────────────────────────────────┘
                            ↕
┌─────────────────────────────────────────────────────────────┐
│ SERVER SIDE (w26server/mirror1/mirror2)                     │
│ ┌──────────────────────────────────────────────────────┐   │
│ │ main()                                               │   │
│ │ → accept() connection                                │   │
│ │ → acquireGlobalConnectionNumber()                    │   │
│ │ → determineWhichServerShouldHandleConnection()      │   │
│ │   ├─ 0: This server handles                          │   │
│ │   │   → fork() child                                 │   │
│ │   │   → crequest(socket)                             │   │
│ │   │     ├─ handle "dirlist"                          │   │
│ │   │     ├─ handle "fn"                               │   │
│ │   │     ├─ handle "fz"                               │   │
│ │   │     ├─ handle "ft"                               │   │
│ │   │     ├─ handle "fdb"                              │   │
│ │   │     └─ handle "fda"                              │   │
│ │   │        → nftw() + callbacks                      │   │
│ │   │        → Create tar archive                      │   │
│ │   │        → Send "FILESIZE X\n" + binary            │   │
│ │   └─ 1 or 2: REDIRECT to mirror                      │   │
│ │       → send("REDIRECT host port")                   │   │
│ └──────────────────────────────────────────────────────┘   │
└─────────────────────────────────────────────────────────────┘
                            ↕
┌─────────────────────────────────────────────────────────────┐
│ SHARED STATE                                                │
│ ~/.w26_connection_counter.txt (file lock access)           │
│ Files (nftw traversal)                                      │
│ Tar archives (temporary)                                    │
└─────────────────────────────────────────────────────────────┘
```

---

## 🔑 Key Concepts Summary

### **1. Load Balancing Distribution**
- Connection #1-2 → w26server handles
- Connection #3-4 → Redirect to mirror1
- Connection #5-6 → Redirect to mirror2
- Connection #7+ → Round-robin to all 3

### **2. Counter File Lock**
- Purpose: Atomic read-increment-write
- Mechanism: fcntl() with F_WRLCK
- Result: Each server gets unique connection number

### **3. Three Server Processes**
- **w26server** (port 5000): Main entry point & decision router
- **mirror1** (port 5001): Handles connections 3-4, then round-robin
- **mirror2** (port 5002): Handles connections 5-6, then round-robin
- All share same code, all read same counter file

### **4. Client-Side Validation**
- Commands checked BEFORE sending to server
- Reduces server load
- Faster user feedback

### **5. Directory Traversal**
- Uses nftw() (new file tree walk)
- Callbacks for name, size, extension, date searches
- Creates tar archives for bulk transfer
- Exact byte counting prevents truncation

### **6. Three Response Types**
- Text: Plain ASCII (dirlist, error messages)
- REDIRECT: Auto-reconnect client to mirror
- FILESIZE: Binary tar.gz files with exact byte count

---

## 📚 How These Files Work Together

```
WORKFLOW_EXPLANATION.md
    ↓
    Explains OVERALL system architecture
    Shows connection flow & load balancing
    ↓
    References specific functions...

→ FUNCTION_REFERENCE.md
    ↓
    Explains EACH function in detail
    Shows parameters & return values
    ↓
    References specific data structures...

→ DATA_STRUCTURES_AND_FILES.md
    ↓
    Explains data storage & formats
    Shows memory layouts
    ↓
    Completes the picture!
```

---

## 🚀 Step-by-Step: How to Use These Documents

### **To Understand a New Client Command (e.g., "fz 1000 5000"):**

1. **Start with WORKFLOW_EXPLANATION.md**
   - Read "PHASE 2: User Command Input & Validation"
   - See the flow: input → validate → send → receive

2. **Check FUNCTION_REFERENCE.md**
   - Look up `validateCommandSyntax()`: See size validation logic
   - Look up `receiveAndHandleServerResponse()`: See binary handling
   - Look up `handleFileSizeRangeSearch()`: See server processing

3. **Refer to DATA_STRUCTURES_AND_FILES.md**
   - See "Network Message Formats": How "FILESIZE X\n" is sent
   - See "Data Flow Example": Complete "fz 1000 5000" execution
   - See "Global Variables Lifecycle": When variables are set

### **To Debug a Redirect Issue:**

1. **WORKFLOW_EXPLANATION.md**
   - Scenario 2: Shows redirect happening at connection #3
   - Phase 3: Explains determineWhichServerShouldHandleConnection()

2. **FUNCTION_REFERENCE.md**
   - `acquireGlobalConnectionNumber()`: How counter increments
   - `determineWhichServerShouldHandleConnection()`: Load balance logic
   - `receiveAndHandleServerResponse()`: Client parsing REDIRECT message

3. **DATA_STRUCTURES_AND_FILES.md**
   - Shared Counter File: Why file locking matters
   - Network Message Formats: REDIRECT syntax

---

## 📋 Commands Supported

Each command has its own handler. To find info about any command:

| Command | Find in FUNCTION_REFERENCE | Find in WORKFLOW |
|---------|---|---|
| `dirlist -a` | handleDirlistAlphabetical() | PHASE 5 |
| `dirlist -t` | handleDirlistByCreationTime() | PHASE 5 |
| `fn <name>` | handleFileNameSearch() + fileTreeWalkCallbackForNameSearch() | PHASE 5 |
| `fz <s1> <s2>` | handleFileSizeRangeSearch() + fileTreeWalkCallbackForSizeRangeSearch() | PHASE 5 |
| `ft <ext...>` | handleFileTypeExtensionSearch() + fileTreeWalkCallbackForExtensionSearch() | PHASE 5 |
| `fdb <date>` | handleFilesCreatedBeforeDate() + fileTreeWalkCallbackForDateBeforeSearch() | PHASE 5 |
| `fda <date>` | handleFilesCreatedAfterDate() + fileTreeWalkCallbackForDateAfterSearch() | PHASE 5 |
| `quitc` | crequest() (case statement at end) | PHASE 5 |

---

## 💾 File Storage Summary

| File | Location | Creator | Purpose |
|------|----------|---------|---------|
| Shared Counter | `~/.w26_connection_counter.txt` | All servers | Load balance tracking |
| Tar List | `~/.w26_tar_list.txt` | Server (any) | Temp file list for tar |
| Tar Archive | `~/.w26_temp.tar.gz` | Server (any) | Temp binary archive |
| Project Dir | `~/project/` | Client | Downloads storage |
| Downloaded Tar | `~/project/temp.tar.gz` | Client | Archive before extract |

---

## 🎓 Learning Path

**Recommended reading order:**

1. **Start Here**: WORKFLOW_EXPLANATION.md
   - Read: System Architecture, Phase 1-3
   - Time: 15 minutes
   - Goal: Understand how client connects and how load balancing works

2. **Then**: WORKFLOW_EXPLANATION.md
   - Read: Phase 4-5, Load Balancing Logic
   - Time: 15 minutes
   - Goal: Understand redirects and server-side processing

3. **Next**: FUNCTION_REFERENCE.md
   - Read: Client Functions section
   - Time: 20 minutes
   - Goal: Understand validation and response handling

4. **Then**: FUNCTION_REFERENCE.md
   - Read: Server Functions (main through crequest)
   - Time: 20 minutes
   - Goal: Understand connection acceptance and routing

5. **Then**: FUNCTION_REFERENCE.md
   - Read: Handler Functions (handleDirlist... through handleFda...)
   - Time: 20 minutes
   - Goal: Understand command processing

6. **Finally**: DATA_STRUCTURES_AND_FILES.md
   - Read: All sections
   - Time: 20 minutes
   - Goal: Understand data storage and formats

**Total: ~110 minutes for complete understanding**

---

## ✅ Verification Checklist

After reading these documents, you should be able to answer:

- [ ] What happens when you run `./w26server 5000 5001 5002`?
- [ ] Why does client validation happen before sending to server?
- [ ] How does the shared counter file prevent duplicate connection numbers?
- [ ] What's the difference between w26server handling a command vs. redirecting?
- [ ] How does a tar archive get sent without corruption?
- [ ] Why does nftw() use callbacks instead of a simple loop?
- [ ] What happens if two servers try to increment the counter at the same time?
- [ ] How does the client know when to extract a tar file vs. print text?
- [ ] Why are temporary files created and then deleted?
- [ ] How would you add a new command (e.g., "fsize" for exact file size)?

---

## 📞 Quick Reference

### **Connection Numbers & Load Balancing**
```
#1 → w26server
#2 → w26server
#3 → mirror1
#4 → mirror1
#5 → mirror2
#6 → mirror2
#7 → w26server (round-robin: (7-1)%3=0)
#8 → mirror1
#9 → mirror2
#10 → w26server
```

### **Response Types**
```
Starts with "REDIRECT" → Redirect needed, return 1
Starts with "FILESIZE" → Binary tar, download exact bytes
Other text            → Print response, return 0
No data / error       → Disconnect, return -1
```

### **Global Variables Used**
```
Client:
  - redirectHostname, redirectPort, commandToResendAfterRedirect, hasCommandToResend

Server:
  - configuredMirror1Port, configuredMirror2Port
  - totalClientConnectionsHandledByThisServer
  - fileSearchCompletedFlag, matchingFilesCount
  - activeMinimumSizeForSearch, activeMaximumSizeForSearch
  - activeExtensionSearchTerms, activeExtensionSearchCount
  - activeDateSearchCutoffTimestamp
  - currentTreeWalkFileDescriptor, searchResultFilePath, searchResultFileStatInfo
```

---

## 🎯 Final Notes

These three documents form a **complete technical reference** for your load-balanced file search system:

✅ **WORKFLOW_EXPLANATION.md** = System architecture & flow (the BIG PICTURE)
✅ **FUNCTION_REFERENCE.md** = Function details & interactions (the COMPONENTS)
✅ **DATA_STRUCTURES_AND_FILES.md** = Data storage & formats (the STORAGE)

Together, they explain:
- ✅ WHO does what (which function)
- ✅ WHAT they do (purpose)
- ✅ WHEN they do it (sequence)
- ✅ WHERE data is stored (files & memory)
- ✅ HOW they interact (function calls & data flow)
- ✅ WHY they were designed this way (design decisions)

Use these documents for:
- 📖 Learning the system
- 🐛 Debugging issues
- ✨ Adding new features
- 📝 Lab documentation
- 🎓 Viva preparation

Good luck with your ASP lab!

