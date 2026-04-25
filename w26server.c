// I built this as the main server because I wanted one stable entry point for the client.
// I used a shared counter file because all three server processes need one common sequence.
// I kept the distribution deterministic so testing is predictable and easy to explain in viva.
// Connection rule I implemented:
// 1-2 -> w26server, 3-4 -> mirror1, 5-6 -> mirror2, then round-robin from 7 onward.

#ifndef _XOPEN_SOURCE
#define _XOPEN_SOURCE 500
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <sys/wait.h>
#include <dirent.h>
#include <sys/stat.h>
#include <time.h>
#include <fcntl.h>
#include <ftw.h>
#include <errno.h>
#include <ctype.h>
#include <signal.h>

// I keep the server settings together here so the behavior stays easy to tune.
#define MAXIMUM_COMMAND_BUFFER_SIZE 1024
#define MAXIMUM_RESPONSE_BUFFER_SIZE 8192
#define MAXIMUM_DIRECTORY_ENTRIES 500
#define SERVER_LISTEN_BACKLOG 10

// I keep redirect target ports configurable so load balancing works on any open ports.
int configuredMirror1Port = -1;
int configuredMirror2Port = -1;

// I moved the counter to $HOME so all three servers on different machines
// can share it via NFS instead of each machine having its own /tmp copy.
char sharedConnectionCounterFilePath[512] = {0};
void initSharedCounterPath(void);

 // I keep these shared variables here because the handlers rely on the same search state.
// I use this counter for round-robin tracking inside this process.
int totalClientConnectionsHandledByThisServer = 0;

// I use this flag to stop a file search once the answer is ready.
int fileSearchCompletedFlag = 0;

// I keep the matching file paths here until I package them for the client.
char *matchingFilesPathCollectionArray[MAXIMUM_DIRECTORY_ENTRIES];
int matchingFilesCount = 0;

// I store the active size range here while the search is running.
long activeMinimumSizeForSearch = 0;
long activeMaximumSizeForSearch = 0;

// I store the requested extensions here for the current extension search.
char *activeExtensionSearchTerms[3] = {NULL, NULL, NULL};
int activeExtensionSearchCount = 0;

// I store the cutoff timestamp here for the current date-based search.
time_t activeDateSearchCutoffTimestamp = 0;

// I use these fields while walking the tree and building the response.
int currentTreeWalkFileDescriptor = -1;
char searchResultFilePath[4096] = "";
struct stat searchResultFileStatInfo;

// STRUCTURE DEFINITIONS
// I use this structure to keep directory names and timestamps together for sorting.
typedef struct {
    char directoryName[256];
    time_t creationTime;
} DirectoryEntryWithTimestamp;

 // I list the function prototypes here so the file stays organized.
int acquireGlobalConnectionNumber(void);
int determineWhichServerShouldHandleConnection(int connectionNumber);
void resetSharedConnectionCounterForFreshStart(void);
void crequest(int connectedClientSocketDescriptor);

void handleDirlistAlphabetical(int connectedClientSocketDescriptor);
void handleDirlistByCreationTime(int connectedClientSocketDescriptor);
void handleFileNameSearch(int connectedClientSocketDescriptor, char *targetFileName);
void handleFileSizeRangeSearch(int connectedClientSocketDescriptor, 
                                long minimumFileSizeInBytes, 
                                long maximumFileSizeInBytes);
void handleFileTypeExtensionSearch(int connectedClientSocketDescriptor, 
                                     char **extensionListArray, 
                                     int numberOfExtensions);
void handleFilesCreatedBeforeDate(int connectedClientSocketDescriptor, 
                                    char *cutoffDateString);
void handleFilesCreatedAfterDate(int connectedClientSocketDescriptor, 
                                   char *cutoffDateString);

char *formatFilePermissionsAsString(mode_t filePermissionMode);
void trimWhitespaceFromString(char *inputString);
int compareDirectoriesByName(const void *firstDirectory, const void *secondDirectory);
int compareDirectoriesByCreationTime(const void *firstDirectory, const void *secondDirectory);
int fileTreeWalkCallbackForNameSearch(const char *filePath, 
                                        const struct stat *fileStatistics, 
                                        int fileTypeFlag, 
                                        struct FTW *ftwStructure);
int fileTreeWalkCallbackForSizeRangeSearch(const char *filePath, 
                                             const struct stat *fileStatistics, 
                                             int fileTypeFlag, 
                                             struct FTW *ftwStructure);
int fileTreeWalkCallbackForExtensionSearch(const char *filePath, 
                                             const struct stat *fileStatistics, 
                                             int fileTypeFlag, 
                                             struct FTW *ftwStructure);
int fileTreeWalkCallbackForDateBeforeSearch(const char *filePath, 
                                              const struct stat *fileStatistics, 
                                              int fileTypeFlag, 
                                              struct FTW *ftwStructure);
int fileTreeWalkCallbackForDateAfterSearch(const char *filePath, 
                                             const struct stat *fileStatistics, 
                                             int fileTypeFlag, 
                                             struct FTW *ftwStructure);

 // I initialize the shared counter path at runtime so it uses $HOME.
void initSharedCounterPath(void) {
    char *home = getenv("HOME");
    if (home == NULL) home = "/tmp";
    snprintf(sharedConnectionCounterFilePath, sizeof(sharedConnectionCounterFilePath),
             "%s/.w26_connection_counter.txt", home);
}

 // I manage the shared counter file here.

//
 // I read and increment the global connection counter safely with file locking.
 // The counter lives in /tmp/w26_connection_counter.txt, and the function exits if that fails.
 //
int acquireGlobalConnectionNumber(void) {
    int counterFileDescriptor;
    int globalConnectionNumber = 1;
    
    //  Open counter file for reading and writing, creating if doesn't exist
    counterFileDescriptor = open(sharedConnectionCounterFilePath, 
                                  O_CREAT | O_RDWR, 
                                  S_IRUSR | S_IWUSR | S_IRGRP | S_IROTH);
    
    if (counterFileDescriptor < 0) {
        perror("ERROR: Failed to open shared counter file");
        exit(EXIT_FAILURE);
    }
    
    //  Apply exclusive lock to prevent race conditions
    struct flock lockConfiguration = {0};
    lockConfiguration.l_type = F_WRLCK; //  Write lock
    lockConfiguration.l_whence = SEEK_SET; //  Lock from start of file
    lockConfiguration.l_start = 0; //  Lock entire file
    lockConfiguration.l_len = 0;
    
    if (fcntl(counterFileDescriptor, F_SETLK, &lockConfiguration) == -1) {
        perror("ERROR: Failed to acquire lock on counter file");
        close(counterFileDescriptor);
        exit(EXIT_FAILURE);
    }
    
    //  Read current counter value if file has content
    char counterValueBuffer[32] = {0};
    ssize_t bytesRead = read(counterFileDescriptor, counterValueBuffer, sizeof(counterValueBuffer) - 1);
    
    if (bytesRead > 0) {
        globalConnectionNumber = atoi(counterValueBuffer) + 1;
    }
    
    //  Write updated counter back to file
    lseek(counterFileDescriptor, 0, SEEK_SET);
    snprintf(counterValueBuffer, sizeof(counterValueBuffer), "%d", globalConnectionNumber);
    
    if (write(counterFileDescriptor, counterValueBuffer, strlen(counterValueBuffer)) < 0) {
        perror("ERROR: Failed to write to counter file");
        close(counterFileDescriptor);
        exit(EXIT_FAILURE);
    }
    
    //  Release lock and close file
    lockConfiguration.l_type = F_UNLCK;
    fcntl(counterFileDescriptor, F_SETLK, &lockConfiguration);
    close(counterFileDescriptor);
    
    return globalConnectionNumber;
}

 // LOAD BALANCING LOGIC

//
 // determineWhichServerShouldHandleConnection()
 // Intend: Determine which server should handle a given connection number
 //    based on the assignment rules:
 //         - Connections 1-2: w26server (0)
 //          - Connections 3-4: mirror1 (1)
 //          - Connections 5-6: mirror2 (2)
 //          - Connections 7+: Cycle through servers
 // PARAMETERS: connectionNumber - The connection sequence number (1-based)
 // RETURNS: 0 = w26server, 1 = mirror1, 2 = mirror2
 //
int determineWhichServerShouldHandleConnection(int connectionNumber) {
    //  Handling initial groups of 2 connections
    if (connectionNumber <= 2) {
        return 0; //  w26server
    } else if (connectionNumber <= 4) {
        return 1; //  mirror1
    } else if (connectionNumber <= 6) {
        return 2; //  mirror2
    } else {
        //  For connections 7 and beyond, apply round-robin logic
        int adjustedIndexForRoundRobin = (connectionNumber - 7) % 3;
        return adjustedIndexForRoundRobin; //  0, 1, 2 cycling
    }
}

//
 // resetSharedConnectionCounterForFreshStart()
 // Intend: Reset global connection counter so each fresh server session starts
 //          from connection #1 for predictable load balancing during testing.
 
void resetSharedConnectionCounterForFreshStart(void) {
    int counterFileDescriptor = open(sharedConnectionCounterFilePath,
                                     O_CREAT | O_TRUNC | O_WRONLY,
                                     S_IRUSR | S_IWUSR | S_IRGRP | S_IROTH);
    if (counterFileDescriptor < 0) {
        perror("WARNING: Failed to reset shared counter file");
        return;
    }

    if (write(counterFileDescriptor, "0", 1) < 0) {
        perror("WARNING: Failed to initialize shared counter value");
    }
    close(counterFileDescriptor);
}
 // COMMAND HANDLER FUNCTIONS


 // formatFilePermissionsAsString()
 // Intend: Convert Unix file permission mode into human-readable format
 //          (e.g., "-rwxr-xr-x")
 // PARAMETERS: filePermissionMode - The st_mode field from struct stat
 // RETURNS: Pointer to statically allocated string with permissions
 //
char *formatFilePermissionsAsString(mode_t filePermissionMode) {
    static char permissionStringBuffer[11] = {0};
    
    //  Determine file type
    if (S_ISDIR(filePermissionMode)) {
        permissionStringBuffer[0] = 'd';
    } else if (S_ISLNK(filePermissionMode)) {
        permissionStringBuffer[0] = 'l';
    } else {
        permissionStringBuffer[0] = '-';
    }
    
    //  Owner permissions
    permissionStringBuffer[1] = (filePermissionMode & S_IRUSR) ? 'r' : '-';
    permissionStringBuffer[2] = (filePermissionMode & S_IWUSR) ? 'w' : '-';
    permissionStringBuffer[3] = (filePermissionMode & S_IXUSR) ? 'x' : '-';
    
    //  Group permissions
    permissionStringBuffer[4] = (filePermissionMode & S_IRGRP) ? 'r' : '-';
    permissionStringBuffer[5] = (filePermissionMode & S_IWGRP) ? 'w' : '-';
    permissionStringBuffer[6] = (filePermissionMode & S_IXGRP) ? 'x' : '-';
    
    //  Other permissions
    permissionStringBuffer[7] = (filePermissionMode & S_IROTH) ? 'r' : '-';
    permissionStringBuffer[8] = (filePermissionMode & S_IWOTH) ? 'w' : '-';
    permissionStringBuffer[9] = (filePermissionMode & S_IXOTH) ? 'x' : '-';
    permissionStringBuffer[10] = '\0';
    
    return permissionStringBuffer;
}


 // trimWhitespaceFromString()
 // Intend: Remove leading and trailing whitespace from a string
 // PARAMETERS: inputString - Pointer to string to be trimmed (modified in-place)
 
void trimWhitespaceFromString(char *inputString) {
    if (inputString == NULL) return;
    
    //  Remove leading whitespace
    int firstNonWhitespaceIndex = 0;
    while (isspace((unsigned char)inputString[firstNonWhitespaceIndex])) {
        firstNonWhitespaceIndex++;
    }
    
    //  Shift non-whitespace portion to beginning
    if (firstNonWhitespaceIndex > 0) {
        memmove(inputString, inputString + firstNonWhitespaceIndex, 
                strlen(inputString) - firstNonWhitespaceIndex + 1);
    }
    
    //  Remove trailing whitespace
    int lastCharacterIndex = strlen(inputString) - 1;
    while (lastCharacterIndex >= 0 && isspace((unsigned char)inputString[lastCharacterIndex])) {
        inputString[lastCharacterIndex] = '\0';
        lastCharacterIndex--;
    }
}


 // compareDirectoriesByName()
 // Intend: Comparator function for qsort - compare directory names alphabetically
 //
int compareDirectoriesByName(const void *firstDirectory, const void *secondDirectory) {
    const DirectoryEntryWithTimestamp *dir1 = (const DirectoryEntryWithTimestamp *)firstDirectory;
    const DirectoryEntryWithTimestamp *dir2 = (const DirectoryEntryWithTimestamp *)secondDirectory;
    int cmp = strcasecmp(dir1->directoryName, dir2->directoryName);
    if (cmp == 0) {
        return strcmp(dir1->directoryName, dir2->directoryName);
    }
    return cmp;
}


 // I compare two directories by creation time so qsort can keep the oldest first.
 //
int compareDirectoriesByCreationTime(const void *firstDirectory, const void *secondDirectory) {
    const DirectoryEntryWithTimestamp *dir1 = (const DirectoryEntryWithTimestamp *)firstDirectory;
    const DirectoryEntryWithTimestamp *dir2 = (const DirectoryEntryWithTimestamp *)secondDirectory;
    
    if (dir1->creationTime < dir2->creationTime) return -1;
    if (dir1->creationTime > dir2->creationTime) return 1;
    return 0;
}


 // I handle "dirlist -a" by listing the server's subdirectories in alphabetical order.
 // PARAMETERS: connectedClientSocketDescriptor - socket used to send the response back
 
void handleDirlistAlphabetical(int connectedClientSocketDescriptor) {
    char *serverHomeDirectoryPath = getenv("HOME");
    if (serverHomeDirectoryPath == NULL) {
        send(connectedClientSocketDescriptor, "ERROR: Could not determine home directory", 41, 0);
        return;
    }
    
    DIR *homeDirectoryPointer = opendir(serverHomeDirectoryPath);
    if (homeDirectoryPointer == NULL) {
        perror("ERROR: Failed to open home directory");
        send(connectedClientSocketDescriptor, "ERROR: Failed to open home directory", 35, 0);
        return;
    }
    
    // I collect the subdirectories first so I can sort them before replying.
    DirectoryEntryWithTimestamp alphabeticallySortedDirectoryNamesList[MAXIMUM_DIRECTORY_ENTRIES];
    int directoryCountInHomeFolder = 0;
    
    struct dirent *directoryEntryPointer;
    while ((directoryEntryPointer = readdir(homeDirectoryPointer)) != NULL) {
        if (strcmp(directoryEntryPointer->d_name, ".") == 0 || 
            strcmp(directoryEntryPointer->d_name, "..") == 0) {
            continue;
        }
        
        char fullDirectoryPath[4096];
        snprintf(fullDirectoryPath, sizeof(fullDirectoryPath), "%s/%s", 
                 serverHomeDirectoryPath, directoryEntryPointer->d_name);
        
        struct stat fileStatusInfo;
        if (stat(fullDirectoryPath, &fileStatusInfo) == 0 && S_ISDIR(fileStatusInfo.st_mode)) {
            if (directoryCountInHomeFolder < MAXIMUM_DIRECTORY_ENTRIES) {
                strcpy(alphabeticallySortedDirectoryNamesList[directoryCountInHomeFolder].directoryName,
                       directoryEntryPointer->d_name);
                alphabeticallySortedDirectoryNamesList[directoryCountInHomeFolder].creationTime = 
                    fileStatusInfo.st_mtime;
                directoryCountInHomeFolder++;
            }
        }
    }
    closedir(homeDirectoryPointer);
    
    // I send the final list back to the client.
    char responseBuffer[MAXIMUM_RESPONSE_BUFFER_SIZE] = {0};
    
    if (directoryCountInHomeFolder == 0) {
        strcpy(responseBuffer, "No subdirectories found");
    } else {
        // I sort the directories alphabetically.
        qsort(alphabeticallySortedDirectoryNamesList, directoryCountInHomeFolder,
              sizeof(DirectoryEntryWithTimestamp), compareDirectoriesByName);
        
        // I build the response with one directory name per line.
        // I track the current length so I never overflow the buffer.
        size_t currentResponseLength = 0;
        for (int i = 0; i < directoryCountInHomeFolder; i++) {
            size_t nameLength = strlen(alphabeticallySortedDirectoryNamesList[i].directoryName);
            size_t extraNewline = (i < directoryCountInHomeFolder - 1) ? 1 : 0;
            if (currentResponseLength + nameLength + extraNewline >= MAXIMUM_RESPONSE_BUFFER_SIZE - 1) {
                break; // I stop here to avoid overflowing the buffer.
            }
            strcat(responseBuffer, alphabeticallySortedDirectoryNamesList[i].directoryName);
            currentResponseLength = currentResponseLength + nameLength;
            if (extraNewline) {
                strcat(responseBuffer, "\n");
                currentResponseLength = currentResponseLength + 1;
            }
        }
    }
    
    send(connectedClientSocketDescriptor, responseBuffer, strlen(responseBuffer), 0);
}


 // I handle "dirlist -t" by listing the subdirectories sorted by creation time.
 // PARAMETERS: connectedClientSocketDescriptor - socket used to send the response back
 
void handleDirlistByCreationTime(int connectedClientSocketDescriptor) {
    char *serverHomeDirectoryPath = getenv("HOME");
    if (serverHomeDirectoryPath == NULL) {
        send(connectedClientSocketDescriptor, "ERROR: Could not determine home directory", 41, 0);
        return;
    }
    
    DIR *homeDirectoryPointer = opendir(serverHomeDirectoryPath);
    if (homeDirectoryPointer == NULL) {
        perror("ERROR: Failed to open home directory");
        send(connectedClientSocketDescriptor, "ERROR: Failed to open home directory", 35, 0);
        return;
    }
    
    // I collect the subdirectories first so I can sort them before replying.
    DirectoryEntryWithTimestamp timeOrderedDirectoryEntriesList[MAXIMUM_DIRECTORY_ENTRIES];
    int directoryCountInHomeFolder = 0;
    
    struct dirent *directoryEntryPointer;
    while ((directoryEntryPointer = readdir(homeDirectoryPointer)) != NULL) {
        if (strcmp(directoryEntryPointer->d_name, ".") == 0 || 
            strcmp(directoryEntryPointer->d_name, "..") == 0) {
            continue;
        }
        
        char fullDirectoryPath[4096];
        snprintf(fullDirectoryPath, sizeof(fullDirectoryPath), "%s/%s", 
                 serverHomeDirectoryPath, directoryEntryPointer->d_name);
        
        struct stat fileStatusInfo;
        if (stat(fullDirectoryPath, &fileStatusInfo) == 0 && S_ISDIR(fileStatusInfo.st_mode)) {
            if (directoryCountInHomeFolder < MAXIMUM_DIRECTORY_ENTRIES) {
                strcpy(timeOrderedDirectoryEntriesList[directoryCountInHomeFolder].directoryName,
                       directoryEntryPointer->d_name);
                timeOrderedDirectoryEntriesList[directoryCountInHomeFolder].creationTime = 
                    fileStatusInfo.st_mtime;
                directoryCountInHomeFolder++;
            }
        }
    }
    closedir(homeDirectoryPointer);
    
    // I send the final list back to the client.
    char responseBuffer[MAXIMUM_RESPONSE_BUFFER_SIZE] = {0};
    
    if (directoryCountInHomeFolder == 0) {
        strcpy(responseBuffer, "No subdirectories found");
    } else {
        // I sort the directories by creation time, oldest first.
        qsort(timeOrderedDirectoryEntriesList, directoryCountInHomeFolder,
              sizeof(DirectoryEntryWithTimestamp), compareDirectoriesByCreationTime);
        
        // I build the response with one directory name per line.
        // I track the current length so I never overflow the buffer.
        size_t currentResponseLength = 0;
        for (int i = 0; i < directoryCountInHomeFolder; i++) {
            size_t nameLength = strlen(timeOrderedDirectoryEntriesList[i].directoryName);
            size_t extraNewline = (i < directoryCountInHomeFolder - 1) ? 1 : 0;
            if (currentResponseLength + nameLength + extraNewline >= MAXIMUM_RESPONSE_BUFFER_SIZE - 1) {
                break; // I stop here to avoid overflowing the buffer.
            }
            strcat(responseBuffer, timeOrderedDirectoryEntriesList[i].directoryName);
            currentResponseLength = currentResponseLength + nameLength;
            if (extraNewline) {
                strcat(responseBuffer, "\n");
                currentResponseLength = currentResponseLength + 1;
            }
        }
    }
    
    send(connectedClientSocketDescriptor, responseBuffer, strlen(responseBuffer), 0);
}


 // I use this callback during file-name searches to capture the first match.
 //
int fileTreeWalkCallbackForNameSearch(const char *filePath, 
                                       const struct stat *fileStatistics, 
                                       int fileTypeFlag, 
                                       struct FTW *ftwStructure) {
    if (fileSearchCompletedFlag) {
        return 1;
    }
    
    //  Only processing regular files
    if (fileTypeFlag == FTW_F) {
        const char *fileNamePart = filePath + ftwStructure->base;
        if (strcmp(fileNamePart, searchResultFilePath) == 0) {
            strcpy(searchResultFilePath, filePath);
            memcpy(&searchResultFileStatInfo, fileStatistics, sizeof(struct stat));
            fileSearchCompletedFlag = 1;
            return 1;
        }
    }
    
    return 0;
}


 // I handle "fn <filename>" by finding the first matching file and returning its details.
 // PARAMETERS: connectedClientSocketDescriptor - socket used to send the response
 //             targetFileName - file name I am searching for

void handleFileNameSearch(int connectedClientSocketDescriptor, char *targetFileName) {
    char *serverHomeDirectoryPath = getenv("HOME");
    if (serverHomeDirectoryPath == NULL) {
        send(connectedClientSocketDescriptor, "ERROR: Could not determine home directory", 41, 0);
        return;
    }
    
    // I reset the shared search state before starting a new lookup.
    fileSearchCompletedFlag = 0;
    strcpy(searchResultFilePath, targetFileName);
    
    // I walk the directory tree to find the file.
    int walkResult = nftw(serverHomeDirectoryPath, fileTreeWalkCallbackForNameSearch, 20, FTW_PHYS);
    (void)walkResult;
    
    char responseBuffer[MAXIMUM_RESPONSE_BUFFER_SIZE] = {0};
    
    if (fileSearchCompletedFlag) {
        // I format the response with the file details.
        long foundFileSizeInBytes = searchResultFileStatInfo.st_size;
        char *foundFilePermissions = formatFilePermissionsAsString(searchResultFileStatInfo.st_mode);
        
        // I convert the timestamp into YYYY-MM-DD format for readability.
        time_t foundFileModificationTime = searchResultFileStatInfo.st_mtime;
        struct tm *timeInfo = localtime(&foundFileModificationTime);
        char foundFileDateString[11];
        strftime(foundFileDateString, sizeof(foundFileDateString), "%Y-%m-%d", timeInfo);
        
        snprintf(responseBuffer, sizeof(responseBuffer),
                 "Filename: %s\nSize: %ld bytes\nDate: %s\nPermissions: %s",
                 targetFileName, foundFileSizeInBytes, foundFileDateString, foundFilePermissions);
    } else {
        strcpy(responseBuffer, "File not found");
    }
    
    send(connectedClientSocketDescriptor, responseBuffer, strlen(responseBuffer), 0);
}


 // I use this callback to collect files that fall inside the requested size range.
 //
int fileTreeWalkCallbackForSizeRangeSearch(const char *filePath, 
                                            const struct stat *fileStatistics, 
                                            int fileTypeFlag, 
                                            struct FTW *ftwStructure) {
    (void)ftwStructure;

    if (fileTypeFlag == FTW_F && fileStatistics != NULL) {
        long fileSizeInBytes = (long)fileStatistics->st_size;
        if (fileSizeInBytes >= activeMinimumSizeForSearch &&
            fileSizeInBytes <= activeMaximumSizeForSearch &&
            matchingFilesCount < MAXIMUM_DIRECTORY_ENTRIES) {
            matchingFilesPathCollectionArray[matchingFilesCount] = strdup(filePath);
            if (matchingFilesPathCollectionArray[matchingFilesCount] != NULL) {
                matchingFilesCount++;
            }
        }
    }

    return 0;
}


 // I handle "fz <size1> <size2>" by packaging every file in the requested size range.
 //
void handleFileSizeRangeSearch(int connectedClientSocketDescriptor, 
                                long minimumFileSizeInBytes, 
                                long maximumFileSizeInBytes) {
    char *serverHomeDirectoryPath = getenv("HOME");
    if (serverHomeDirectoryPath == NULL) {
        send(connectedClientSocketDescriptor, "ERROR: Could not determine home directory", 41, 0);
        return;
    }

    char temporaryTarArchivePath[512];
    snprintf(temporaryTarArchivePath, sizeof(temporaryTarArchivePath), "%s/.w26_temp.tar.gz", serverHomeDirectoryPath);
    unlink(temporaryTarArchivePath);
    
    matchingFilesCount = 0;
    activeMinimumSizeForSearch = minimumFileSizeInBytes;
    activeMaximumSizeForSearch = maximumFileSizeInBytes;

    // I walk the home directory recursively and collect matching files.
    int walkResult = nftw(serverHomeDirectoryPath,
                          fileTreeWalkCallbackForSizeRangeSearch,
                          20,
                          FTW_PHYS);
    (void)walkResult;
    
    char responseBuffer[MAXIMUM_RESPONSE_BUFFER_SIZE] = {0};
    
    if (matchingFilesCount == 0) {
        strcpy(responseBuffer, "No file found");
    } else {
        char fileListPath[512];
        snprintf(fileListPath, sizeof(fileListPath), "%s/.w26_tar_list.txt", serverHomeDirectoryPath);

        FILE *fileListPointer = fopen(fileListPath, "w");
        if (fileListPointer == NULL) {
            strcpy(responseBuffer, "ERROR: Failed to create file list");
            goto cleanup_size_matches;
        }

        for (int i = 0; i < matchingFilesCount && i < MAXIMUM_DIRECTORY_ENTRIES; i++) {
            fprintf(fileListPointer, "%s\n", matchingFilesPathCollectionArray[i]);
        }
        fclose(fileListPointer);

        char tarArchiveCreationCommand[4096];
        snprintf(tarArchiveCreationCommand,
                 sizeof(tarArchiveCreationCommand),
                 "tar cPzf '%s' -T '%s'",
                 temporaryTarArchivePath,
                 fileListPath);

        int tarExecutionResult = system(tarArchiveCreationCommand);
        unlink(fileListPath);
        if (access(temporaryTarArchivePath, F_OK) == 0) {
            // I send the tar file back to the client.
            FILE *tarFilePointer = fopen(temporaryTarArchivePath, "rb");
            if (tarFilePointer) {
                // I send the file size first so the client knows exactly when to stop reading.
                fseek(tarFilePointer, 0, SEEK_END);
                long tarFileSize = ftell(tarFilePointer);
                rewind(tarFilePointer);
                char fileSizeHeader[64];
                snprintf(fileSizeHeader, sizeof(fileSizeHeader), "FILESIZE %ld\n", tarFileSize);
                send(connectedClientSocketDescriptor, fileSizeHeader, strlen(fileSizeHeader), 0);

                char fileBuffer[4096];
                size_t bytesRead;
                while ((bytesRead = fread(fileBuffer, 1, sizeof(fileBuffer), tarFilePointer)) > 0) {
                    send(connectedClientSocketDescriptor, fileBuffer, bytesRead, 0);
                }
                fclose(tarFilePointer);
                unlink(temporaryTarArchivePath);

                for (int i = 0; i < matchingFilesCount; i++) {
                    free(matchingFilesPathCollectionArray[i]);
                    matchingFilesPathCollectionArray[i] = NULL;
                }
                matchingFilesCount = 0;

                return;
            }
        }
        strcpy(responseBuffer, "ERROR: Failed to create tar archive");
    }

cleanup_size_matches:

    for (int i = 0; i < matchingFilesCount; i++) {
        free(matchingFilesPathCollectionArray[i]);
        matchingFilesPathCollectionArray[i] = NULL;
    }
    matchingFilesCount = 0;
    
    send(connectedClientSocketDescriptor, responseBuffer, strlen(responseBuffer), 0);
}

 // I use this callback to collect files that match the requested extensions.
 //
int fileTreeWalkCallbackForExtensionSearch(const char *filePath, 
                                            const struct stat *fileStatistics, 
                                            int fileTypeFlag, 
                                            struct FTW *ftwStructure) {
    (void)fileStatistics;
    (void)ftwStructure;

    if (fileTypeFlag != FTW_F) {
        return 0;
    }

    const char *lastDotPointer = strrchr(filePath, '.');
    if (lastDotPointer == NULL || *(lastDotPointer + 1) == '\0') {
        return 0;
    }

    const char *fileExtension = lastDotPointer + 1;

    for (int i = 0; i < activeExtensionSearchCount; i++) {
        const char *requestedExtension = activeExtensionSearchTerms[i];
        if (requestedExtension == NULL) {
            continue;
        }

        while (*requestedExtension == '.') {
            requestedExtension++;
        }

        if (*requestedExtension == '\0') {
            continue;
        }

        if (strcmp(fileExtension, requestedExtension) == 0) {
            if (matchingFilesCount < MAXIMUM_DIRECTORY_ENTRIES) {
                matchingFilesPathCollectionArray[matchingFilesCount] = strdup(filePath);
                if (matchingFilesPathCollectionArray[matchingFilesCount] != NULL) {
                    matchingFilesCount++;
                }
            }
            break;
        }
    }

    return 0;
}


 // I handle "ft <ext1> [ext2] [ext3]" by packaging files that match the requested extensions.
 //
void handleFileTypeExtensionSearch(int connectedClientSocketDescriptor, 
                                     char **extensionListArray, 
                                     int numberOfExtensions) {
    char *serverHomeDirectoryPath = getenv("HOME");
    if (serverHomeDirectoryPath == NULL) {
        send(connectedClientSocketDescriptor, "ERROR: Could not determine home directory", 41, 0);
        return;
    }
    
    matchingFilesCount = 0;
    activeExtensionSearchCount = 0;

    for (int i = 0; i < numberOfExtensions && i < 3; i++) {
        activeExtensionSearchTerms[i] = extensionListArray[i];
        activeExtensionSearchCount++;
    }

    char temporaryTarArchivePath[512];
    snprintf(temporaryTarArchivePath, sizeof(temporaryTarArchivePath), "%s/.w26_temp.tar.gz", serverHomeDirectoryPath);
    unlink(temporaryTarArchivePath);

    int walkResult = nftw(serverHomeDirectoryPath,
                          fileTreeWalkCallbackForExtensionSearch,
                          20,
                          FTW_PHYS);

    if (walkResult < 0) {
        send(connectedClientSocketDescriptor, "ERROR: Failed to search files", 29, 0);
        goto cleanup_extension_matches;
    }

    if (matchingFilesCount == 0) {
        send(connectedClientSocketDescriptor, "No file found", 13, 0);
        goto cleanup_extension_matches;
    }

    char fileListPath[512];
    snprintf(fileListPath, sizeof(fileListPath), "%s/.w26_ext_tar_list.txt", serverHomeDirectoryPath);

    FILE *fileListPointer = fopen(fileListPath, "w");
    if (fileListPointer == NULL) {
        send(connectedClientSocketDescriptor, "ERROR: Failed to create file list", 33, 0);
        goto cleanup_extension_matches;
    }

    for (int i = 0; i < matchingFilesCount && i < MAXIMUM_DIRECTORY_ENTRIES; i++) {
        fprintf(fileListPointer, "%s\n", matchingFilesPathCollectionArray[i]);
    }
    fclose(fileListPointer);

    char tarArchiveCreationCommand[4096];
    snprintf(tarArchiveCreationCommand,
             sizeof(tarArchiveCreationCommand),
             "tar cPzf '%s' -T '%s'",
             temporaryTarArchivePath,
             fileListPath);

    int tarExecutionResult = system(tarArchiveCreationCommand);
    unlink(fileListPath);

    if (access(temporaryTarArchivePath, F_OK) == 0) {
        FILE *tarFilePointer = fopen(temporaryTarArchivePath, "rb");
        if (tarFilePointer != NULL) {
            // I send the file size first so the client knows exactly when to stop reading.
            fseek(tarFilePointer, 0, SEEK_END);
            long tarFileSize = ftell(tarFilePointer);
            rewind(tarFilePointer);
            char fileSizeHeader[64];
            snprintf(fileSizeHeader, sizeof(fileSizeHeader), "FILESIZE %ld\n", tarFileSize);
            send(connectedClientSocketDescriptor, fileSizeHeader, strlen(fileSizeHeader), 0);

            char fileBuffer[4096];
            size_t bytesRead;
            while ((bytesRead = fread(fileBuffer, 1, sizeof(fileBuffer), tarFilePointer)) > 0) {
                send(connectedClientSocketDescriptor, fileBuffer, bytesRead, 0);
            }
            fclose(tarFilePointer);
            unlink(temporaryTarArchivePath);
            goto cleanup_extension_matches;
        }
    }

    send(connectedClientSocketDescriptor, "ERROR: Failed to create tar archive", 35, 0);

cleanup_extension_matches:
    for (int i = 0; i < matchingFilesCount; i++) {
        free(matchingFilesPathCollectionArray[i]);
        matchingFilesPathCollectionArray[i] = NULL;
    }
    matchingFilesCount = 0;

    for (int i = 0; i < 3; i++) {
        activeExtensionSearchTerms[i] = NULL;
    }
    activeExtensionSearchCount = 0;
}


 // I use this callback to collect files modified before the cutoff date.
 //
int fileTreeWalkCallbackForDateBeforeSearch(const char *filePath, 
                                             const struct stat *fileStatistics, 
                                             int fileTypeFlag, 
                                             struct FTW *ftwStructure) {
    (void)ftwStructure;

    if (fileTypeFlag == FTW_F && fileStatistics != NULL) {
        // I use <= here because spec says "date of creation is <= date".
        if (fileStatistics->st_mtime <= activeDateSearchCutoffTimestamp) {
            if (matchingFilesCount < MAXIMUM_DIRECTORY_ENTRIES) {
                matchingFilesPathCollectionArray[matchingFilesCount] = strdup(filePath);
                if (matchingFilesPathCollectionArray[matchingFilesCount] != NULL) {
                    matchingFilesCount++;
                }
            }
        }
    }

    return 0;
}


//
 // I handle "fdb <YYYY-MM-DD>" by packaging files modified before the given date.
 //
void handleFilesCreatedBeforeDate(int connectedClientSocketDescriptor, 
                                   char *cutoffDateString) {
    char *serverHomeDirectoryPath = getenv("HOME");
    if (serverHomeDirectoryPath == NULL) {
        send(connectedClientSocketDescriptor, "ERROR: Could not determine home directory", 41, 0);
        return;
    }
    
    int yearValue = 0, monthValue = 0, dayValue = 0;
    if (sscanf(cutoffDateString, "%d-%d-%d", &yearValue, &monthValue, &dayValue) != 3) {
        send(connectedClientSocketDescriptor, "ERROR: Invalid date format. Use YYYY-MM-DD", 43, 0);
        return;
    }

    struct tm cutoffDateTime = {0};
    cutoffDateTime.tm_year = yearValue - 1900;
    cutoffDateTime.tm_mon = monthValue - 1;
    cutoffDateTime.tm_mday = dayValue;
    // I set the cutoff to end of day (23:59:59) so files created any time
    // on the given date are included by the <= comparison.
    cutoffDateTime.tm_hour = 23;
    cutoffDateTime.tm_min = 59;
    cutoffDateTime.tm_sec = 59;

    activeDateSearchCutoffTimestamp = mktime(&cutoffDateTime);
    if (activeDateSearchCutoffTimestamp == (time_t)-1) {
        send(connectedClientSocketDescriptor, "ERROR: Failed to parse date", 27, 0);
        return;
    }

    matchingFilesCount = 0;

    char temporaryTarArchivePath[512];
    snprintf(temporaryTarArchivePath, sizeof(temporaryTarArchivePath), "%s/.w26_temp.tar.gz", serverHomeDirectoryPath);
    unlink(temporaryTarArchivePath);

    int walkResult = nftw(serverHomeDirectoryPath,
                          fileTreeWalkCallbackForDateBeforeSearch,
                          20,
                          FTW_PHYS);
    if (walkResult < 0) {
        send(connectedClientSocketDescriptor, "ERROR: Failed to search files", 29, 0);
        goto cleanup_date_before_matches;
    }

    if (matchingFilesCount == 0) {
        send(connectedClientSocketDescriptor, "No file found", 13, 0);
        goto cleanup_date_before_matches;
    }

    char fileListPath[512];
    snprintf(fileListPath, sizeof(fileListPath), "%s/.w26_date_before_list.txt", serverHomeDirectoryPath);

    FILE *fileListPointer = fopen(fileListPath, "w");
    if (fileListPointer == NULL) {
        send(connectedClientSocketDescriptor, "ERROR: Failed to create file list", 33, 0);
        goto cleanup_date_before_matches;
    }

    for (int i = 0; i < matchingFilesCount && i < MAXIMUM_DIRECTORY_ENTRIES; i++) {
        fprintf(fileListPointer, "%s\n", matchingFilesPathCollectionArray[i]);
    }
    fclose(fileListPointer);

    char tarArchiveCreationCommand[4096];
    snprintf(tarArchiveCreationCommand,
             sizeof(tarArchiveCreationCommand),
             "tar cPzf '%s' -T '%s'",
             temporaryTarArchivePath,
             fileListPath);

    int tarExecutionResult = system(tarArchiveCreationCommand);
    unlink(fileListPath);
    if (access(temporaryTarArchivePath, F_OK) == 0) {
        FILE *tarFilePointer = fopen(temporaryTarArchivePath, "rb");
        if (tarFilePointer != NULL) {
            // I send the file size first so the client knows exactly when to stop reading.
            fseek(tarFilePointer, 0, SEEK_END);
            long tarFileSize = ftell(tarFilePointer);
            rewind(tarFilePointer);
            char fileSizeHeader[64];
            snprintf(fileSizeHeader, sizeof(fileSizeHeader), "FILESIZE %ld\n", tarFileSize);
            send(connectedClientSocketDescriptor, fileSizeHeader, strlen(fileSizeHeader), 0);

            char fileBuffer[4096];
            size_t bytesRead;
            while ((bytesRead = fread(fileBuffer, 1, sizeof(fileBuffer), tarFilePointer)) > 0) {
                send(connectedClientSocketDescriptor, fileBuffer, bytesRead, 0);
            }
            fclose(tarFilePointer);
            unlink(temporaryTarArchivePath);
            goto cleanup_date_before_matches;
        }
    }

    send(connectedClientSocketDescriptor, "ERROR: Failed to create tar archive", 35, 0);

cleanup_date_before_matches:
    for (int i = 0; i < matchingFilesCount; i++) {
        free(matchingFilesPathCollectionArray[i]);
        matchingFilesPathCollectionArray[i] = NULL;
    }
    matchingFilesCount = 0;
}


 // I use this callback to collect files modified after the cutoff date.
 //
int fileTreeWalkCallbackForDateAfterSearch(const char *filePath, 
                                            const struct stat *fileStatistics, 
                                            int fileTypeFlag, 
                                            struct FTW *ftwStructure) {
    (void)ftwStructure;

    if (fileTypeFlag == FTW_F && fileStatistics != NULL) {
        // I use >= here because spec says "date of creation is >= date".
        if (fileStatistics->st_mtime >= activeDateSearchCutoffTimestamp) {
            if (matchingFilesCount < MAXIMUM_DIRECTORY_ENTRIES) {
                matchingFilesPathCollectionArray[matchingFilesCount] = strdup(filePath);
                if (matchingFilesPathCollectionArray[matchingFilesCount] != NULL) {
                    matchingFilesCount++;
                }
            }
        }
    }

    return 0;
}


 // I handle "fda <YYYY-MM-DD>" by packaging files modified after the given date.
 //
void handleFilesCreatedAfterDate(int connectedClientSocketDescriptor, 
                                  char *cutoffDateString) {
    char *serverHomeDirectoryPath = getenv("HOME");
    if (serverHomeDirectoryPath == NULL) {
        send(connectedClientSocketDescriptor, "ERROR: Could not determine home directory", 41, 0);
        return;
    }
    
    int yearValue = 0, monthValue = 0, dayValue = 0;
    if (sscanf(cutoffDateString, "%d-%d-%d", &yearValue, &monthValue, &dayValue) != 3) {
        send(connectedClientSocketDescriptor, "ERROR: Invalid date format. Use YYYY-MM-DD", 43, 0);
        return;
    }

    struct tm cutoffDateTime = {0};
    cutoffDateTime.tm_year = yearValue - 1900;
    cutoffDateTime.tm_mon = monthValue - 1;
    cutoffDateTime.tm_mday = dayValue;
    // I set the cutoff to start of day (00:00:00) so files created any time
    // on the given date are included by the >= comparison.
    cutoffDateTime.tm_hour = 0;
    cutoffDateTime.tm_min = 0;
    cutoffDateTime.tm_sec = 0;

    activeDateSearchCutoffTimestamp = mktime(&cutoffDateTime);
    if (activeDateSearchCutoffTimestamp == (time_t)-1) {
        send(connectedClientSocketDescriptor, "ERROR: Failed to parse date", 27, 0);
        return;
    }

    matchingFilesCount = 0;

    char temporaryTarArchivePath[512];
    snprintf(temporaryTarArchivePath, sizeof(temporaryTarArchivePath), "%s/.w26_temp.tar.gz", serverHomeDirectoryPath);
    unlink(temporaryTarArchivePath);

    int walkResult = nftw(serverHomeDirectoryPath,
                          fileTreeWalkCallbackForDateAfterSearch,
                          20,
                          FTW_PHYS);
    if (walkResult < 0) {
        send(connectedClientSocketDescriptor, "ERROR: Failed to search files", 29, 0);
        goto cleanup_date_after_matches;
    }

    if (matchingFilesCount == 0) {
        send(connectedClientSocketDescriptor, "No file found", 13, 0);
        goto cleanup_date_after_matches;
    }

    char fileListPath[512];
    snprintf(fileListPath, sizeof(fileListPath), "%s/.w26_date_after_list.txt", serverHomeDirectoryPath);

    FILE *fileListPointer = fopen(fileListPath, "w");
    if (fileListPointer == NULL) {
        send(connectedClientSocketDescriptor, "ERROR: Failed to create file list", 33, 0);
        goto cleanup_date_after_matches;
    }

    for (int i = 0; i < matchingFilesCount && i < MAXIMUM_DIRECTORY_ENTRIES; i++) {
        fprintf(fileListPointer, "%s\n", matchingFilesPathCollectionArray[i]);
    }
    fclose(fileListPointer);

    char tarArchiveCreationCommand[4096];
    snprintf(tarArchiveCreationCommand,
             sizeof(tarArchiveCreationCommand),
             "tar cPzf '%s' -T '%s'",
             temporaryTarArchivePath,
             fileListPath);

    int tarExecutionResult = system(tarArchiveCreationCommand);
    unlink(fileListPath);
    if (access(temporaryTarArchivePath, F_OK) == 0) {
        FILE *tarFilePointer = fopen(temporaryTarArchivePath, "rb");
        if (tarFilePointer != NULL) {
            // I send the file size first so the client knows exactly when to stop reading.
            fseek(tarFilePointer, 0, SEEK_END);
            long tarFileSize = ftell(tarFilePointer);
            rewind(tarFilePointer);
            char fileSizeHeader[64];
            snprintf(fileSizeHeader, sizeof(fileSizeHeader), "FILESIZE %ld\n", tarFileSize);
            send(connectedClientSocketDescriptor, fileSizeHeader, strlen(fileSizeHeader), 0);

            char fileBuffer[4096];
            size_t bytesRead;
            while ((bytesRead = fread(fileBuffer, 1, sizeof(fileBuffer), tarFilePointer)) > 0) {
                send(connectedClientSocketDescriptor, fileBuffer, bytesRead, 0);
            }
            fclose(tarFilePointer);
            unlink(temporaryTarArchivePath);
            goto cleanup_date_after_matches;
        }
    }

    send(connectedClientSocketDescriptor, "ERROR: Failed to create tar archive", 35, 0);

cleanup_date_after_matches:
    for (int i = 0; i < matchingFilesCount; i++) {
        free(matchingFilesPathCollectionArray[i]);
        matchingFilesPathCollectionArray[i] = NULL;
    }
    matchingFilesCount = 0;
}


 // I run the client request handler in a forked child process.

 // I use this function to receive client commands and route them to the right handler.
 // PARAMETERS: connectedClientSocketDescriptor - socket connected to the client
 //
void crequest(int connectedClientSocketDescriptor) {
    char receivedCommandBuffer[MAXIMUM_COMMAND_BUFFER_SIZE];
    char commandCopy[MAXIMUM_COMMAND_BUFFER_SIZE];
    
    while (1) {
        // I receive the next command from the client.
        memset(receivedCommandBuffer, 0, sizeof(receivedCommandBuffer));
        ssize_t bytesReceivedFromClient = recv(connectedClientSocketDescriptor, 
                                                receivedCommandBuffer, 
                                                sizeof(receivedCommandBuffer) - 1, 0);
        
        if (bytesReceivedFromClient <= 0) {
            // I close the connection when the client disconnects.
            close(connectedClientSocketDescriptor);
            exit(EXIT_SUCCESS);
        }
        
        // I process the command after trimming extra spaces.
        strcpy(commandCopy, receivedCommandBuffer);
        trimWhitespaceFromString(commandCopy);
        
        // I parse the command and dispatch it to the correct handler.
        if (strncmp(commandCopy, "dirlist -a", 10) == 0) {
            handleDirlistAlphabetical(connectedClientSocketDescriptor);
        } else if (strncmp(commandCopy, "dirlist -t", 10) == 0) {
            handleDirlistByCreationTime(connectedClientSocketDescriptor);
        } else if (strncmp(commandCopy, "fn ", 3) == 0) {
            char targetFileName[256];
            sscanf(commandCopy + 3, "%s", targetFileName);
            handleFileNameSearch(connectedClientSocketDescriptor, targetFileName);
        } else if (strncmp(commandCopy, "fz ", 3) == 0) {
            long minSize, maxSize;
            sscanf(commandCopy + 3, "%ld %ld", &minSize, &maxSize);
            handleFileSizeRangeSearch(connectedClientSocketDescriptor, minSize, maxSize);
        } else if (strncmp(commandCopy, "ft ", 3) == 0) {
            // I parse the extension list into separate values.
            char *extensions[3] = {NULL, NULL, NULL};
            char extensionsCopy[256];
            strcpy(extensionsCopy, commandCopy + 3);
            
            int extensionCount = 0;
            char *token = strtok(extensionsCopy, " ");
            while (token && extensionCount < 3) {
                extensions[extensionCount] = malloc(strlen(token) + 1);
                strcpy(extensions[extensionCount], token);
                extensionCount++;
                token = strtok(NULL, " ");
            }
            
            if (extensionCount > 0) {
                handleFileTypeExtensionSearch(connectedClientSocketDescriptor, extensions, extensionCount);
            }
            
            for (int i = 0; i < extensionCount; i++) {
                free(extensions[i]);
            }
        } else if (strncmp(commandCopy, "fdb ", 4) == 0) {
            char cutoffDateString[11];
            sscanf(commandCopy + 4, "%s", cutoffDateString);
            handleFilesCreatedBeforeDate(connectedClientSocketDescriptor, cutoffDateString);
        } else if (strncmp(commandCopy, "fda ", 4) == 0) {
            char cutoffDateString[11];
            sscanf(commandCopy + 4, "%s", cutoffDateString);
            handleFilesCreatedAfterDate(connectedClientSocketDescriptor, cutoffDateString);
        } else if (strcmp(commandCopy, "quitc") == 0) {
            // I send the acknowledgement and then exit cleanly.
            send(connectedClientSocketDescriptor, "ACK", 3, 0);
            close(connectedClientSocketDescriptor);
            exit(EXIT_SUCCESS);
        } else {
            // I tell the client when the command is not recognized.
            send(connectedClientSocketDescriptor, "Invalid command", 15, 0);
        }
    }
}

 // I keep the main server startup logic here.

//
//
 // I use main() to start the server, listen for connections, and apply load balancing.
 // PARAMETERS: argc - argument count (2 to 4)
 //             argv - argument vector
 //                    argv[1] = w26server port (required)
 //                    argv[2] = mirror1 port (optional, default: w26server_port + 1)
 //                    argv[3] = mirror2 port (optional, default: w26server_port + 2)
 // RETURNS: EXIT_SUCCESS on normal exit, EXIT_FAILURE on error
 //
int main(int argumentCount, char *argumentValues[]) {
    // I validate the command-line arguments first.
    if (argumentCount < 2 || argumentCount > 4) {
        fprintf(stderr, "USAGE: %s <w26_port> [mirror1_port] [mirror2_port]\n", argumentValues[0]);
        fprintf(stderr, "EXAMPLE: %s 5000 5001 5002\n", argumentValues[0]);
        exit(EXIT_FAILURE);
    }
    
    // I parse the port number from the command-line argument.
    int serverPortNumber = atoi(argumentValues[1]);
    if (serverPortNumber <= 0 || serverPortNumber > 65535) {
        fprintf(stderr, "ERROR: Invalid port number. Must be between 1 and 65535\n");
        exit(EXIT_FAILURE);
    }

    configuredMirror1Port = (argumentCount >= 3) ? atoi(argumentValues[2]) : serverPortNumber + 1;
    configuredMirror2Port = (argumentCount >= 4) ? atoi(argumentValues[3]) : serverPortNumber + 2;

    if (configuredMirror1Port <= 0 || configuredMirror1Port > 65535 ||
        configuredMirror2Port <= 0 || configuredMirror2Port > 65535) {
        fprintf(stderr, "ERROR: Mirror ports must be between 1 and 65535\n");
        exit(EXIT_FAILURE);
    }

    if (configuredMirror1Port == serverPortNumber || configuredMirror2Port == serverPortNumber ||
        configuredMirror1Port == configuredMirror2Port) {
        fprintf(stderr, "ERROR: w26server/mirror ports must be different from each other\n");
        exit(EXIT_FAILURE);
    }
    
    // I set up a SIGCHLD handler so finished child processes get reaped
    // automatically instead of lingering as zombies between connections.
    struct sigaction sigchildAction;
    sigchildAction.sa_handler = SIG_DFL;
    sigemptyset(&sigchildAction.sa_mask);
    sigchildAction.sa_flags = SA_RESTART | SA_NOCLDWAIT;
    sigaction(SIGCHLD, &sigchildAction, NULL);

    // I create the TCP socket that will listen for incoming clients.
    int serverListeningSocketDescriptor = socket(AF_INET, SOCK_STREAM, 0);
    if (serverListeningSocketDescriptor < 0) {
        perror("ERROR: Failed to create server socket");
        exit(EXIT_FAILURE);
    }
    
    // I enable SO_REUSEADDR so quick restarts do not hit "Address already in use".
    int socketReuseAddressOption = 1;
    if (setsockopt(serverListeningSocketDescriptor, SOL_SOCKET, SO_REUSEADDR,
                   &socketReuseAddressOption, sizeof(socketReuseAddressOption)) < 0) {
        perror("ERROR: Failed to set SO_REUSEADDR");
        close(serverListeningSocketDescriptor);
        exit(EXIT_FAILURE);
    }
    
    // I build the server address structure next.
    struct sockaddr_in serverNetworkAddressConfiguration = {0};
    serverNetworkAddressConfiguration.sin_family = AF_INET;
    serverNetworkAddressConfiguration.sin_addr.s_addr = INADDR_ANY;
    serverNetworkAddressConfiguration.sin_port = htons(serverPortNumber);
    
    // I bind the socket to the chosen address and port.
    if (bind(serverListeningSocketDescriptor, 
             (struct sockaddr *)&serverNetworkAddressConfiguration,
             sizeof(serverNetworkAddressConfiguration)) < 0) {
        perror("ERROR: Failed to bind socket to port");
        close(serverListeningSocketDescriptor);
        exit(EXIT_FAILURE);
    }
        
    // I start listening for incoming connections.
    if (listen(serverListeningSocketDescriptor, SERVER_LISTEN_BACKLOG) < 0) {
        perror("ERROR: Failed to listen on socket");
        close(serverListeningSocketDescriptor);
        exit(EXIT_FAILURE);
    }

    // I initialize the counter path now so it points to $HOME instead of /tmp.
    initSharedCounterPath();

    // I reset the shared counter so each fresh run starts at connection #1.
    resetSharedConnectionCounterForFreshStart();
    
    printf("w26server is listening on port %d...\n", serverPortNumber);
        printf("Load-balance redirect targets: mirror1=%d, mirror2=%d\n",
            configuredMirror1Port, configuredMirror2Port);
    printf("Waiting for client connections...\n");
    
    // I stay in the main loop accepting and handling client connections.
    while (1) {
        // I accept the next incoming client connection.
        struct sockaddr_in connectedClientNetworkAddress = {0};
        socklen_t clientAddressLength = sizeof(connectedClientNetworkAddress);
        
        int incomingClientSocketDescriptor = accept(serverListeningSocketDescriptor,
                                                     (struct sockaddr *)&connectedClientNetworkAddress,
                                                     &clientAddressLength);
        
        if (incomingClientSocketDescriptor < 0) {
            perror("ERROR: Failed to accept client connection");
            continue;
        }
        
        // I fetch the global connection number for load balancing.
        int currentGlobalConnectionNumber = acquireGlobalConnectionNumber();
        int serverThatShouldHandleThisConnection = 
            determineWhichServerShouldHandleConnection(currentGlobalConnectionNumber);
        
        printf("Received connection #%d from %s:%d\n",
               currentGlobalConnectionNumber,
               inet_ntoa(connectedClientNetworkAddress.sin_addr),
               ntohs(connectedClientNetworkAddress.sin_port));
        
        // I check whether this server should handle the connection or redirect it.
        if (serverThatShouldHandleThisConnection == 0) {
            // I let w26server handle this connection directly.
            
            // I fork a child process so the client work stays isolated.
            pid_t forkedChildProcessId = fork();
            
            if (forkedChildProcessId < 0) {
                perror("ERROR: Failed to fork child process");
                close(incomingClientSocketDescriptor);
                continue;
            }
            
            if (forkedChildProcessId == 0) {
                // I let the child process handle the client request.
                close(serverListeningSocketDescriptor); // The child does not need the listener socket.
                crequest(incomingClientSocketDescriptor); // I keep handling the client in a loop.
                exit(EXIT_SUCCESS);
            } else {
                // I return the parent to listening for more connections.
                close(incomingClientSocketDescriptor); // The parent closes the client socket.
                totalClientConnectionsHandledByThisServer++;
                
                // I reap child processes so finished workers do not linger.
                int reapStatus;
                while (waitpid(-1, &reapStatus, WNOHANG) > 0) {
                    // I keep reaping any remaining finished children.
                }
            }
        } else {
            // I redirect this connection to mirror1 or mirror2.
            // I send the server's own IP (the one the client connected to)
            // instead of "localhost" so clients on other machines reach the right host.
            
            // I grab the IP the client used to reach this server.
            struct sockaddr_in serverSideAddress;
            socklen_t serverAddrLen = sizeof(serverSideAddress);
            getsockname(incomingClientSocketDescriptor,
                        (struct sockaddr *)&serverSideAddress, &serverAddrLen);
            char *serverIPString = inet_ntoa(serverSideAddress.sin_addr);
            
            char redirectionMessage[256];
            if (serverThatShouldHandleThisConnection == 1) {
                // I redirect to mirror1 using the configured runtime port.
                snprintf(redirectionMessage, sizeof(redirectionMessage),
                         "REDIRECT %s %d", serverIPString, configuredMirror1Port);
            } else {
                // I redirect to mirror2 using the configured runtime port.
                snprintf(redirectionMessage, sizeof(redirectionMessage),
                         "REDIRECT %s %d", serverIPString, configuredMirror2Port);
            }
            
            send(incomingClientSocketDescriptor, redirectionMessage, 
                 strlen(redirectionMessage), 0);
            close(incomingClientSocketDescriptor);
        }
    }
    
    //  This code is unreachable but included for completeness
    close(serverListeningSocketDescriptor);
    return EXIT_SUCCESS;
}
