# Function Reference & Interaction Guide

## 📚 All Functions Explained

---

## CLIENT SIDE FUNCTIONS (client.c)

### **1. main(int argc, char *argv[])**
**File:** client.c, lines 450-810
**Purpose:** Entry point; establishes initial connection & main command loop

**Parameters:**
- `argc`: Argument count (must be 3)
- `argv[1]`: Server IP (e.g., "127.0.0.1")
- `argv[2]`: Server port (e.g., "5000")

**Execution Flow:**
```
1. Validate arguments (argc == 3)
2. Parse IP & port
3. createProjectDirectoryIfNotExists()
4. socket() → AF_INET, SOCK_STREAM
5. inet_pton() to convert IP
6. connect() to server
7. Print connection success
8. while(1) loop:
   a. If shouldReconnect: Handle redirect reconnection
   b. Read user input via fgets()
   c. trimWhitespaceFromInputString()
   d. If "help": Display command list
   e. validateCommandSyntax()
   f. send() command to server
   g. receiveAndHandleServerResponse()
   h. If redirect: Set shouldReconnect=1
9. close() socket on quitc or EOF
```

**Global Variables Used:**
- `redirectHostname`, `redirectPort`
- `commandToResendAfterRedirect`, `hasCommandToResend`

---

### **2. validateCommandSyntax(char *userInputCommand)**
**File:** client.c, lines 176-295
**Purpose:** Catch syntax errors before sending to server (early validation)

**Parameters:**
- `userInputCommand`: User's command string

**Returns:**
- 1 if valid
- 0 if invalid (prints error message)

**Validations Per Command:**

| Command | Checks | Functions Called |
|---------|--------|-------------------|
| `dirlist -a` | Count=2, option is -a or -t | N/A |
| `fn <file>` | Count=2 | N/A |
| `fz <s1> <s2>` | Count=3, both numbers, s1 ≤ s2 | parseLongIntegerFromString() |
| `ft <ext...>` | Count 2-4 (1-3 extensions) | N/A |
| `fdb <date>` | Count=2, date format YYYY-MM-DD | isValidDateFormat() |
| `fda <date>` | Count=2, date format YYYY-MM-DD | isValidDateFormat() |
| `quitc` | Count=1 | N/A |

**Example Validation:**
```c
// For "fz 1000 5000"
tokenCount = 3 ✓
parseLongIntegerFromString("1000", &minSize) → 1000 ✓
parseLongIntegerFromString("5000", &maxSize) → 5000 ✓
minSize <= maxSize (1000 <= 5000) ✓
→ Return 1 (valid)
```

---

### **3. trimWhitespaceFromInputString(char *inputString)**
**File:** client.c, lines 48-68
**Purpose:** Remove leading & trailing whitespace in-place

**Example:**
```
Input:  "  dirlist -a  \n"
Output: "dirlist -a"
```

**Steps:**
1. Find first non-whitespace character
2. memmove() to shift string left
3. Find last non-whitespace character
4. Set '\0' to terminate

---

### **4. parseIntegerFromString(const char *stringValue, int *outputValue)**
**File:** client.c, lines 70-87
**Purpose:** Safely convert string to int with error checking

**Parameters:**
- `stringValue`: String to parse
- `outputValue`: Pointer to store result

**Returns:**
- 1 on success
- 0 on failure (invalid characters, no conversion)

**Mechanism:**
```c
long parsedValue = strtol(stringValue, &endPointer, 10);
// If endPointer still at start, string wasn't a number → failure
// If *endPointer != '\0', has non-numeric suffix → failure
```

---

### **5. parseLongIntegerFromString(const char *stringValue, long *outputValue)**
**File:** client.c, lines 89-107
**Purpose:** Parse long integers (for file sizes which can be large)

**Similar to parseIntegerFromString but:**
- Returns `long` instead of `int`
- Also checks: `parsedValue < 0` (rejects negatives)

---

### **6. isValidDateFormat(const char *dateString)**
**File:** client.c, lines 109-137
**Purpose:** Validate YYYY-MM-DD format

**Checks:**
1. Length must be exactly 10
2. Hyphens at positions 4 and 7
3. Positions 0-3: digits (year)
4. Positions 5-6: digits (month)
5. Positions 8-9: digits (day)
6. Month: 1-12
7. Day: 1-31

```c
// "2026-03-15"
//  0123456789
//         ↑      Position 4 must be '-'
//            ↑   Position 7 must be '-'
```

---

### **7. receiveAndHandleServerResponse(int connectedServerSocketDescriptor)**
**File:** client.c, lines 339-444
**Purpose:** Receive server response & handle 3 response types

**Parameters:**
- `connectedServerSocketDescriptor`: Socket to server

**Returns:**
- 0: Normal text response (print & continue)
- 1: REDIRECT message (need to reconnect)
- -1: Disconnection (exit loop)

**Response Type Detection:**

```
STEP 1: recv() up to 8192 bytes
STEP 2: Check first bytes:

Case 1: Starts with "REDIRECT"
  ├─ sscanf(buffer, "REDIRECT %s %d", hostname, &port)
  ├─ printf("Redirecting to %s:%d...\n", hostname, port)
  ├─ Store in global: redirectHostname, redirectPort
  └─ Return 1 (trigger reconnect in main())

Case 2: Starts with "FILESIZE"
  ├─ sscanf(buffer, "FILESIZE %ld", &expectedSize)
  ├─ Open file: ~/project/temp.tar.gz
  ├─ Find where tar data starts (after \n)
  ├─ Write initial bytes to file
  ├─ Loop: recv() remaining bytes until expectedSize reached
  ├─ Close file
  ├─ Execute: tar xzf ~/project/temp.tar.gz
  ├─ Print "Archive extracted successfully"
  └─ Return 0

Case 3: Text response
  ├─ printf("Server response: <text>")
  └─ Return 0
```

**Critical Detail: Exact Byte Counting for Tar Files**

```c
// Why this matters: Tar files are binary. 
// If we recv() with timeout, we might get:
//   - Incomplete file (truncated)
//   - Extra data (wrong file)
// Solution: Server sends "FILESIZE <bytes>\n"
// Client reads EXACTLY that many bytes

sscanf(buffer, "FILESIZE %ld", &expectedTarSize);
// Parse exact byte count before reading binary data

// Write only expectedTarSize bytes:
while (expectedTarSize > 0) {
    bytesReceived = recv(...);
    if (bytesReceived > expectedTarSize) {
        bytesToWrite = expectedTarSize;  // Truncate excess
    }
    fwrite(data, 1, bytesToWrite, file);
    expectedTarSize -= bytesToWrite;
}
```

---

### **8. createProjectDirectoryIfNotExists(void)**
**File:** client.c, lines 310-336
**Purpose:** Create ~/project directory for file downloads

**Steps:**
1. getenv("HOME")
2. Build path: {HOME}/project
3. stat() to check if exists
4. If not: mkdir() with permissions 0755
5. Print "Created directory: ..."

---

## SERVER SIDE FUNCTIONS (w26server.c / mirror1.c / mirror2.c)

### **1. main(int argc, char *argv[])**
**File:** w26server.c, lines 1173-1355
**Purpose:** Main server initialization & connection acceptance loop

**Arguments:**
```
./w26server <w26_port> [mirror1_port] [mirror2_port]
  - w26_port: Required (e.g., 5000)
  - mirror1_port: Optional (default: w26_port + 1 = 5001)
  - mirror2_port: Optional (default: w26_port + 2 = 5002)
```

**Execution:**
```
1. Validate argumentCount (2-4)
2. Parse serverPortNumber = atoi(argv[1])
3. Validate: 0 < port ≤ 65535

4. Configure mirror ports:
   configuredMirror1Port = (argc >= 3) ? atoi(argv[2]) : serverPortNumber + 1
   configuredMirror2Port = (argc >= 4) ? atoi(argv[3]) : serverPortNumber + 2

5. Validate all unique & in range:
   ├─ Mirror ports in [1, 65535]
   ├─ No duplicates
   └─ Different from w26server port

6. Setup SIGCHLD handler:
   ├─ Set sa_handler = SIG_DFL
   ├─ Set sa_flags = SA_RESTART | SA_NOCLDWAIT
   └─ sigaction(SIGCHLD, &handler)
      [Ensures child zombies are reaped automatically]

7. Create server socket:
   ├─ socket(AF_INET, SOCK_STREAM, 0)
   ├─ setsockopt(SO_REUSEADDR) to allow quick restarts
   └─ Check for errors

8. Bind socket:
   ├─ Build sockaddr_in with:
   │  ├─ sin_family = AF_INET
   │  ├─ sin_addr = INADDR_ANY (all interfaces)
   │  └─ sin_port = htons(serverPortNumber)
   ├─ bind(socket, address, size)
   └─ Check for errors

9. Listen for connections:
   ├─ listen(socket, backlog=10)
   └─ Check for errors

10. Initialize shared counter:
    ├─ initSharedCounterPath() → ~/.w26_connection_counter.txt
    └─ resetSharedConnectionCounterForFreshStart() → write "0"

11. Print startup info:
    ├─ "w26server is listening on port X..."
    ├─ "Load-balance redirect targets: mirror1=Y, mirror2=Z"
    └─ "Waiting for client connections..."

12. MAIN LOOP: while(1) {
        accept() incoming connection
        acquireGlobalConnectionNumber() → #1, #2, #3, etc
        determineWhichServerShouldHandleConnection(#)
        
        if (return == 0):
            fork() child process
            parent: reap zombies, continue loop
            child: crequest(clientSocket), exit
        else:
            Build REDIRECT message with configuredMirror*Port
            send() REDIRECT message
            close() client socket
    }
```

---

### **2. acquireGlobalConnectionNumber(void)**
**File:** w26server.c, lines 118-184
**Purpose:** Atomically read, increment, write counter file

**Returns:** Connection number (1, 2, 3, ...)

**Critical: File Locking**
```
1. Open ~/.w26_connection_counter.txt (create if needed)
2. Apply fcntl() WRITE LOCK (F_WRLCK)
   └─ Blocks other processes from accessing
3. Read current value (e.g., "5")
4. Increment (becomes 6)
5. Seek to file start
6. Write new value "6"
7. Release lock
8. Return 6
```

**Why Locking?**
```
WITHOUT LOCK:
  w26server reads "5"
  (context switch)
  mirror1 reads "5"
  (context switch)
  w26server writes "6", returns 6
  mirror1 writes "6", returns 6
  RESULT: Two connections got same number! ❌ (Wrong)

WITH LOCK:
  w26server applies lock
  w26server reads "5"
  w26server writes "6" (mirror1 waits)
  w26server releases lock
  (context switch)
  mirror1 applies lock
  mirror1 reads "6"
  mirror1 writes "7"
  mirror1 releases lock
  RESULT: Unique increments! ✓ (Correct)
```

---

### **3. determineWhichServerShouldHandleConnection(int connectionNumber)**
**File:** w26server.c, lines 188-215
**Purpose:** Load balancing routing logic

**Algorithm:**
```c
if (connectionNumber <= 2)      return 0;  // w26server
else if (connectionNumber <= 4) return 1;  // mirror1
else if (connectionNumber <= 6) return 2;  // mirror2
else                            return (connectionNumber - 1) % 3;
                                // Round-robin from 7 onward
```

**Distribution:**
```
Connection #  Server
1             w26server (return 0)
2             w26server (return 0)
3             mirror1 (return 1)
4             mirror1 (return 1)
5             mirror2 (return 2)
6             mirror2 (return 2)
7             w26server (return (7-1)%3 = 0)
8             mirror1   (return (8-1)%3 = 1)
9             mirror2   (return (9-1)%3 = 2)
10            w26server (return (10-1)%3 = 0)
```

---

### **4. resetSharedConnectionCounterForFreshStart(void)**
**File:** w26server.c, lines 217-230
**Purpose:** Reset counter to 0 for fresh test runs

**Steps:**
1. Open ~/.w26_connection_counter.txt
2. write("0", 1)
3. close()

**Called:** At w26server startup (not called by mirrors)

---

### **5. trimWhitespaceFromString(char *inputString)**
**File:** w26server.c, lines 275-296
**Purpose:** Same as client side; remove leading/trailing spaces

---

### **6. initSharedCounterPath(void)**
**File:** w26server.c / mirror1.c / mirror2.c
**Purpose:** Initialize path to counter file

```c
void initSharedCounterPath(void) {
    char *home = getenv("HOME");
    if (home == NULL) home = "/tmp";
    snprintf(sharedConnectionCounterFilePath, 512,
             "%s/.w26_connection_counter.txt", home);
}
```

**Why?** Different machines have different $HOME paths

---

### **7. crequest(int connectedClientSocketDescriptor)**
**File:** w26server.c, lines 1088-1160 (called by fork() child)
**Purpose:** Handle client requests in infinite loop until client quits

**Execution:**
```
CHILD PROCESS receives client socket
│
while(1) {
    1. recv(clientSocket, commandBuffer, 1024, 0)
    2. If no data or error: break (disconnect)
    3. Parse command by strncmp():
       
       Case "dirlist -a":
           ├─ Scan to next space: "dirlist"
           └─ handleDirlistAlphabetical(socket)
       
       Case "dirlist -t":
           └─ handleDirlistByCreationTime(socket)
       
       Case "fn ":
           ├─ sscanf next argument
           └─ handleFileNameSearch(socket, filename)
       
       Case "fz ":
           ├─ sscanf two size arguments
           └─ handleFileSizeRangeSearch(socket, size1, size2)
       
       Case "ft ":
           ├─ sscanf up to 3 extensions
           └─ handleFileTypeExtensionSearch(socket, exts[], count)
       
       Case "fdb ":
           ├─ sscanf date string
           └─ handleFilesCreatedBeforeDate(socket, dateStr)
       
       Case "fda ":
           ├─ sscanf date string
           └─ handleFilesCreatedAfterDate(socket, dateStr)
       
       Case "quitc":
           ├─ send(socket, "ACK", 3, 0)
           ├─ close(socket)
           └─ exit(EXIT_SUCCESS)  ← Child terminates
       
       Default:
           ├─ send(socket, "Invalid command", 15, 0)
           └─ Loop continues
}
```

---

### **8. handleDirlistAlphabetical(int connectedClientSocketDescriptor)**
**File:** w26server.c, lines 334-405
**Purpose:** List HOME directories sorted alphabetically

**Steps:**
```
1. getenv("HOME") → home directory path
2. opendir(homePath)
3. Allocate: DirectoryEntryWithTimestamp[] array
4. while (readdir() != NULL):
   ├─ Skip "." and ".."
   ├─ stat() to get creation time
   └─ Store: {name, time} in array
5. qsort(array, count, sizeof, compareDirectoriesByName)
6. Build response string:
   "Directory listing (alphabetical):\n
    dirA (created: 2026-01-01)
    dirB (created: 2026-02-15)
    ..."
7. send(socket, responseBuffer, strlen, 0)
```

---

### **9. handleDirlistByCreationTime(int connectedClientSocketDescriptor)**
**File:** w26server.c, lines 407-482
**Purpose:** List HOME directories sorted by creation time

**Same as above but:**
```
qsort(..., compareDirectoriesByCreationTime)
// Orders by time_t, earliest first
```

---

### **10. compareDirectoriesByName(const void *a, const void *b)**
**File:** w26server.c, lines 301-315
**Purpose:** qsort() comparator for alphabetical order

**Implementation:**
```c
const DirectoryEntryWithTimestamp *dir1 = (const DirectoryEntryWithTimestamp *)a;
const DirectoryEntryWithTimestamp *dir2 = (const DirectoryEntryWithTimestamp *)b;
int cmp = strcasecmp(dir1->directoryName, dir2->directoryName);
if (cmp == 0) cmp = dir1->creationTime - dir2->creationTime;  // Tiebreaker
return cmp;
```

---

### **11. compareDirectoriesByCreationTime(const void *a, const void *b)**
**File:** w26server.c, lines 317-328
**Purpose:** qsort() comparator for time order

---

### **12. handleFileNameSearch(int connectedClientSocketDescriptor, char *targetFileName)**
**File:** w26server.c, lines 516-550
**Purpose:** Find first file matching name via tree walk

**Steps:**
```
1. getenv("HOME")
2. Reset: fileSearchCompletedFlag = 0
3. strcpy(searchResultFilePath, targetFileName)
4. nftw(homePath, fileTreeWalkCallbackForNameSearch, 20, FTW_PHYS)
   └─ Calls callback for every file/dir
5. If fileSearchCompletedFlag == 1:
   ├─ File was found
   ├─ Build response: "File: searchResultFilePath (perms, size, time)"
   └─ send() response
6. Else:
   └─ send(socket, "File not found", ...)
```

---

### **13. fileTreeWalkCallbackForNameSearch(const char *filePath, ...)**
**File:** w26server.c, lines 488-507
**Purpose:** Callback invoked by nftw() for each file/directory

**Parameters:**
- `filePath`: Full path to current item
- `fileStatistics`: struct stat with all file info
- `fileTypeFlag`: FTW_F (file), FTW_D (dir), FTW_SL (symlink)
- `ftwStructure`: nftw metadata

**Logic:**
```c
if (fileSearchCompletedFlag) return FTW_SKIP_SUBTREE;  // Stop early

if (fileTypeFlag == FTW_F) {  // Only check regular files
    if (strstr(filePath, searchResultFilePath) != NULL) {
        // Found a match!
        strcpy(searchResultFilePath, filePath);  // Store full path
        stat(filePath, &searchResultFileStatInfo);
        fileSearchCompletedFlag = 1;
        return FTW_STOP;  // Stop tree walk
    }
}
return 0;  // Continue walking
```

---

### **14. handleFileSizeRangeSearch(int socket, long minSize, long maxSize)**
**File:** w26server.c, lines 581-675
**Purpose:** Find all files in size range [minSize, maxSize] & tar them

**Complex Flow:**
```
1. Initialize:
   ├─ activeMinimumSizeForSearch = minSize
   ├─ activeMaximumSizeForSearch = maxSize
   ├─ matchingFilesCount = 0
   └─ Create temp path: ~/.w26_temp.tar.gz

2. nftw(HOME, fileTreeWalkCallbackForSizeRangeSearch, ...)
   └─ Callback adds all matching files to matchingFilesPathCollectionArray[]

3. If NO files found:
   ├─ send(socket, "No files in size range", ...)
   └─ Return

4. Create tar archive:
   ├─ Open temporary file list: ~/.w26_tar_list.txt
   ├─ Write each matching file path to list
   ├─ Close list
   ├─ system("tar czf ~/.w26_temp.tar.gz --files-from ~/.w26_tar_list.txt")
   └─ unlink(listFile)

5. Check if tar succeeded:
   └─ access(tarPath, F_OK) == 0

6. Get tar file size:
   ├─ fstat() → struct stat
   └─ size = statInfo.st_size

7. Send to client:
   ├─ snprintf("FILESIZE %ld\n", size)
   ├─ send(socket, "FILESIZE..." header)
   ├─ Open tar file
   ├─ Read entire tar in 4096-byte chunks
   ├─ send() each chunk
   ├─ Close tar file

8. Cleanup:
   ├─ unlink(tarPath)
   └─ Free matchingFilesPathCollectionArray[]
```

---

### **15. fileTreeWalkCallbackForSizeRangeSearch(const char *filePath, ...)**
**File:** w26server.c, lines 557-574
**Purpose:** Collect files in size range during nftw()

**Logic:**
```c
if (fileTypeFlag == FTW_F && fileStatistics != NULL) {
    long fileSize = fileStatistics->st_size;
    
    if (fileSize >= activeMinimumSizeForSearch &&
        fileSize <= activeMaximumSizeForSearch) {
        
        // Add to collection
        matchingFilesPathCollectionArray[matchingFilesCount] = strdup(filePath);
        matchingFilesCount++;
    }
}
return 0;  // Continue walking
```

---

### **16. handleFileTypeExtensionSearch(int socket, char **exts[], int count)**
**File:** w26server.c, lines 727-820
**Purpose:** Find files with specified extensions (1-3) & tar

**Same tar flow as handleFileSizeRangeSearch**, but:
```
Callback collects files WHERE:
  - File extension matches one of exts[]
  Example: exts = ["c", "txt"], count = 2
  - Finds: program.c, readme.txt, data.c, notes.txt
  
Callback: fileTreeWalkCallbackForExtensionSearch()
  └─ Gets file extension via strrchr(filePath, '.')
  └─ Compares extension with each in activeExtensionSearchTerms[]
```

---

### **17. handleFilesCreatedBeforeDate & handleFilesCreatedAfterDate**
**File:** w26server.c
**Purpose:** Find files by creation time

**Similar to size/extension but:**
```
1. Convert dateString (YYYY-MM-DD) to time_t:
   ├─ sscanf year, month, day
   ├─ Build struct tm
   └─ mktime() → time_t activeDateSearchCutoffTimestamp

2. Callback checks:
   fileStatistics->st_ctime < activeDateSearchCutoffTimestamp  (fdb)
   OR
   fileStatistics->st_ctime > activeDateSearchCutoffTimestamp  (fda)

3. Rest identical to size search (tar & send)
```

---

### **18. formatFilePermissionsAsString(mode_t mode)**
**File:** w26server.c, lines 240-271
**Purpose:** Convert st_mode to "-rwxr-xr-x" format

**Example Implementation:**
```c
static char permBuf[11];
permBuf[0] = S_ISDIR(mode) ? 'd' : '-';
permBuf[1] = (mode & S_IRUSR) ? 'r' : '-';
permBuf[2] = (mode & S_IWUSR) ? 'w' : '-';
permBuf[3] = (mode & S_IXUSR) ? 'x' : '-';
// ... repeat for group (4-6) and other (7-9)
permBuf[10] = '\0';
return permBuf;
```

---

## 🔄 Function Call Chains

### **For "dirlist -a" command:**
```
client main()
  ├─ validateCommandSyntax("dirlist -a") ✓
  ├─ send("dirlist -a", socket)
  └─ receiveAndHandleServerResponse()

server crequest()
  ├─ recv("dirlist -a", ...)
  ├─ strncmp("dirlist ", 8)
  └─ handleDirlistAlphabetical(socket)
      ├─ opendir(HOME)
      ├─ readdir() + stat() loop
      ├─ qsort(..., compareDirectoriesByName)
      └─ send(response, socket)

client receiveAndHandleServerResponse()
  └─ printf("Server response: ...")
```

### **For "fz 1000 5000" command:**
```
client main()
  ├─ validateCommandSyntax("fz 1000 5000")
  │   ├─ parseLongIntegerFromString("1000", &min) → 1000
  │   ├─ parseLongIntegerFromString("5000", &max) → 5000
  │   └─ Verify: 1000 ≤ 5000 ✓
  ├─ send("fz 1000 5000", socket)
  └─ receiveAndHandleServerResponse()

server crequest()
  ├─ recv("fz 1000 5000", ...)
  ├─ sscanf(cmd, "fz %ld %ld", &size1, &size2)
  └─ handleFileSizeRangeSearch(socket, 1000, 5000)
      ├─ activeMinimumSizeForSearch = 1000
      ├─ activeMaximumSizeForSearch = 5000
      ├─ nftw(HOME, fileTreeWalkCallbackForSizeRangeSearch, ...)
      │   └─ For each file:
      │       └─ fileTreeWalkCallbackForSizeRangeSearch()
      │          └─ If 1000 ≤ filesize ≤ 5000:
      │             └─ matchingFilesPathCollectionArray[count++] = filePath
      ├─ system("tar czf ~/.w26_temp.tar.gz --files-from ...")
      ├─ fstat(tarFile) → size
      ├─ snprintf("FILESIZE %ld\n", size)
      ├─ send("FILESIZE 5432\n...[binary tar data]...")
      └─ unlink(tarFile)

client receiveAndHandleServerResponse()
  ├─ strncmp(buffer, "FILESIZE", 8) → match
  ├─ sscanf("FILESIZE 5432", ...) → 5432 bytes
  ├─ fopen("~/project/temp.tar.gz", "wb")
  ├─ while (5432 > 0): recv() + fwrite()
  ├─ fclose()
  ├─ system("tar xzf ~/project/temp.tar.gz")
  └─ printf("Archive extracted successfully")
```

### **For redirect on connection #5:**
```
client main()
  └─ connect(127.0.0.1:5000)

server main()
  ├─ accept() incoming
  ├─ acquireGlobalConnectionNumber() → 5
  ├─ determineWhichServerShouldHandleConnection(5) → 2 (mirror2)
  ├─ Build: "REDIRECT 127.0.0.1 5002"
  ├─ send(redirectMsg, socket)
  └─ close(socket)

client receiveAndHandleServerResponse()
  ├─ recv(buffer) → "REDIRECT 127.0.0.1 5002"
  ├─ sscanf(..., hostname, &port) → ("127.0.0.1", 5002)
  └─ Return 1 (redirect flag)

client main()
  ├─ shouldReconnect = 1
  └─ Next iteration:
      ├─ close(oldSocket)
      ├─ socket() + connect(127.0.0.1:5002)
      ├─ send(commandToResendAfterRedirect, newSocket)
      └─ receiveAndHandleServerResponse()
```

---

## 📊 Summary Table: Functions & Their Locations

| Function | File | Lines | Purpose |
|----------|------|-------|---------|
| `main()` | client.c | 450-810 | Entry & command loop |
| `validateCommandSyntax()` | client.c | 176-295 | Early error checking |
| `trimWhitespaceFromInputString()` | client.c | 48-68 | String cleanup |
| `parseIntegerFromString()` | client.c | 70-87 | String→int parse |
| `parseLongIntegerFromString()` | client.c | 89-107 | String→long parse |
| `isValidDateFormat()` | client.c | 109-137 | Date validation |
| `receiveAndHandleServerResponse()` | client.c | 339-444 | Response demux |
| `createProjectDirectoryIfNotExists()` | client.c | 310-336 | Create ~/project |
| `main()` | w26server.c | 1173-1355 | Server startup & accept |
| `acquireGlobalConnectionNumber()` | w26server.c | 118-184 | Atomic counter |
| `determineWhichServerShouldHandleConnection()` | w26server.c | 188-215 | Load balance |
| `resetSharedConnectionCounterForFreshStart()` | w26server.c | 217-230 | Reset counter |
| `initSharedCounterPath()` | w26server.c | 100-106 | Counter path |
| `crequest()` | w26server.c | 1088-1160 | Client handler |
| `handleDirlistAlphabetical()` | w26server.c | 334-405 | Alphabet list |
| `handleDirlistByCreationTime()` | w26server.c | 407-482 | Time order list |
| `compareDirectoriesByName()` | w26server.c | 301-315 | qsort comparator |
| `compareDirectoriesByCreationTime()` | w26server.c | 317-328 | qsort comparator |
| `handleFileNameSearch()` | w26server.c | 516-550 | Find by name |
| `fileTreeWalkCallbackForNameSearch()` | w26server.c | 488-507 | Callback: name match |
| `handleFileSizeRangeSearch()` | w26server.c | 581-675 | Find by size |
| `fileTreeWalkCallbackForSizeRangeSearch()` | w26server.c | 557-574 | Callback: size match |
| `handleFileTypeExtensionSearch()` | w26server.c | 727-820 | Find by extension |
| `fileTreeWalkCallbackForExtensionSearch()` | w26server.c | 678-720 | Callback: ext match |
| `handleFilesCreatedBeforeDate()` | w26server.c | 852-953 | Find before date |
| `fileTreeWalkCallbackForDateBeforeSearch()` | w26server.c | 827-845 | Callback: date before match |
| `handleFilesCreatedAfterDate()` | w26server.c | 984-1085 | Find after date |
| `fileTreeWalkCallbackForDateAfterSearch()` | w26server.c | 960-977 | Callback: date after match |
| `formatFilePermissionsAsString()` | w26server.c | 240-271 | Convert mode to "-rwx..." |
| `trimWhitespaceFromString()` | w26server.c | 275-296 | String cleanup |

