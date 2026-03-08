/*
 * U-boot - read and store param on logo partition
 *
 * Copyright (c) 2018 Amlogic, Inc. All rights reserved.
 *
 * Licensed under the GPL-2 or later.
 */

#include <stdlib.h>
#include <config.h>
#include <common.h>
#include <amlogic/logo_param.h>
#include <amlogic/storage_if.h>

#define MAX_UBOOTLOGOPARAM_KEY_LENGTH       32
#define MAX_UBOOTLOGOPARAM_VALUE_LENGTH     524

#define LOGOPARAM_OFFSET_IN_LOGO            0x3F4000 // 4048 * 1024;
#define MAX_LOGOPARAM_SIZE                  0xC000 // 48 * 1024;
#define PROFIX_LOGO_PARAM_VAR "logoparam.var."

typedef struct uboot_logoparam_image {
    uint32_t crc;
    char data[];
} uboot_logoparam_image_t;

typedef struct uboot_logoparam {
    void *image;
    uint32_t *crc;
    char *data;
} uboot_logoparam_t;

typedef struct uboot_logoparam_attribute {
    struct uboot_logoparam_attribute *next;
    char key[MAX_UBOOTLOGOPARAM_KEY_LENGTH];
    char value[MAX_UBOOTLOGOPARAM_VALUE_LENGTH];
} uboot_logoparam_attribute_t;

bool logoparam_initflag = false;
bool logoparam_eraseflag = false;
uboot_logoparam_t logoparamdata;
int logoparamdatasize;
uboot_logoparam_attribute_t logoparamattrheader;

void logoparam_printData(void) { //test func: need to be removed
    char data[2001];
    memset(data, 0, 2001);
    memcpy(data, logoparamdata.data, 2000);

    int i=0;
    int j=0;
    for(;i<2000; i++) {
        if(data[i] == '\0') {
            j = i+1;
            if(data[j] == '\0') {
                break;
            }

            data[i] = ' ';
        }
    }

    printf("Line %d: lji data: %s\n", __LINE__, data);
}

bool logoparam_checkKey(const char * prop_name) {
    if (!prop_name || !(*prop_name)) {
        printf("[logoparam] NULL Key\n");
        return false;
    }

    if (strncmp(prop_name, PROFIX_LOGO_PARAM_VAR, strlen(PROFIX_LOGO_PARAM_VAR)) == 0
        && strlen(prop_name) > strlen(PROFIX_LOGO_PARAM_VAR) )
        return true;

    printf("[logoparam] Invaild Key\n");
    return false;
}

void logoparam_parseattr(void) {
    //printf("func: %s Entrance\n",__func__);
    char *proc = logoparamdata.data;
    char *nextProc;
    uboot_logoparam_attribute_t *attr = &logoparamattrheader;

    do {
        nextProc = proc + strlen(proc) + sizeof(char);
        char *key = strchr(proc, (int)'=');
        if (key != NULL) {
            *key=0;
            strcpy(attr->key, proc);
            strcpy(attr->value, key + sizeof(char));
        } else {
            printf("Error: %s: error need '=' skip this value\n", __func__);
            break;
        }

        if (!(*nextProc)) {
            break;
        }
        proc = nextProc;

        attr->next = (uboot_logoparam_attribute_t *)malloc(sizeof(uboot_logoparam_attribute_t));
        if (attr->next == NULL) {
            printf("Error: %s: parse attribute malloc error\n", __func__);
            break;
        }
        memset(attr->next, 0, sizeof(uboot_logoparam_attribute_t));
        attr = attr->next;
    }while(1);
}

int read_logoparam_struct(void) {
    //printf("func: %s Entrance\n",__func__);
    unsigned char* imageaddr = (unsigned char *)malloc(MAX_LOGOPARAM_SIZE);
    if(imageaddr == NULL){
        printf("Error: %s: Not enough memory for imageaddr\n", __func__);
        return -1;
    }

    logoparamdata.image = imageaddr;
    uboot_logoparam_image_t *ptrimage = (uboot_logoparam_image_t *)imageaddr;
    logoparamdata.crc = &(ptrimage->crc);
    logoparamdata.data = ptrimage->data;

    if(store_read_ops((unsigned char*)"logo", (unsigned char*)(imageaddr),
        LOGOPARAM_OFFSET_IN_LOGO, MAX_LOGOPARAM_SIZE)) {
        printf("Error: %s: store_read_ops failed \n",__func__);
        return -1;
    }
    //logoparam_printData();//test func: need to be removed

    if(*(logoparamdata.crc) == 0) {
        /* At this moment, 
         * thers is no data which was stored on logo partiton,
         * So we do nothing here
         */
        return 0;
    }

    uint32_t crcCalc = crc32(0, (uint8_t *)logoparamdata.data, logoparamdatasize);
    if(crcCalc != *(logoparamdata.crc)) {
        printf("Error: %s: CRC Check SYS_LOGE save_crc=%08x, crcCalc = %08x \n\n",
           __func__, *(logoparamdata.crc), crcCalc);
        return -2;
    }

    logoparam_parseattr();

    return 0;
}

int logoparam_init(void) {
    //printf("func: %s Entrance\n",__func__);
    logoparam_initflag = false;
    memset(&logoparamdata, 0, sizeof(logoparamdata));
    logoparamdatasize = MAX_LOGOPARAM_SIZE - sizeof(uint32_t);
    memset(&logoparamattrheader, 0, sizeof(logoparamattrheader));

    if(read_logoparam_struct() < 0)
        return -1;

    logoparam_initflag = true;
    return 0;
}

char* logoparam_getvalue(const char* key){
    //printf("func: %s Entrance\n",__func__);
    uboot_logoparam_attribute_t *attr = &logoparamattrheader;
    while (attr) {
        if (!strcmp(key, attr->key)) {
            printf("Info: %s: get succeed: key: %s, value: %s\n", __func__,key, attr->value);
            return attr->value;
        }
        attr = attr->next;
    }
    return NULL;
}

int logoparam_setattribute(const char * key,  const char * value, bool createNew) {
    //printf("func: %s Entrance\n",__func__);
    uboot_logoparam_attribute_t *attr = &logoparamattrheader;
    uboot_logoparam_attribute_t *last = attr;
    while (attr) {
        if (!strcmp("", attr->key)) {
            strcpy(attr->key, key);
            strcpy(attr->value, value);
            return 1;
        }
        if (!strcmp(key, attr->key)) {
            strcpy(attr->value, value);
            return 2;
        }
        last = attr;
        attr = attr->next;
    }

    if (createNew) {
        printf("Info: %s: not find key: %s, create it\n", __func__,key);
        attr = (uboot_logoparam_attribute_t *)malloc(sizeof(uboot_logoparam_attribute_t));
        if (attr == NULL) {
            printf("Error: %s: Not enough memory for param\n", __func__);
            return -1;
        }
        last->next = attr;
        memset(attr, 0, sizeof(uboot_logoparam_attribute_t));
        strcpy(attr->key, key);
        strcpy(attr->value, value);
        return 1;
    }
    return 0;
}


/*  attribute revert to sava data*/
int logoparam_formatattribute(void) {
    printf("func: %s Entrance\n",__func__);
    uboot_logoparam_attribute_t *attr = &logoparamattrheader;
    char *data = logoparamdata.data;
    memset(logoparamdata.data, 0, logoparamdatasize);
    int size = 0;

    if(logoparam_eraseflag)
        return 0;

    do {
        size = data - logoparamdata.data;
        if(size >= logoparamdatasize) {
            printf("Error: %s: there is not enough space on /dev/block/logo to store a new param\n", __func__);
            return -1;
        }
        
        int len = sprintf(data, "%s=%s", attr->key, attr->value);
        if (len < (int)(sizeof(char)*3)) {
            printf("Error: %s: Invalid env data key:%s, value:%s\n", __func__,attr->key, attr->value);
        }
        else
            data += len + sizeof(char);

        attr = attr->next;
    } while (attr);

    return 0;
}

//save value to storage flash
int write_logoparam_struct(void) {
    //printf("func: %s Entrance\n",__func__);
    if(logoparam_formatattribute() < 0)
        return -1;

    *(logoparamdata.crc) = crc32(0, (uint8_t *)logoparamdata.data, logoparamdatasize);

    if(logoparam_eraseflag)
        *(logoparamdata.crc) = 0;

    if(store_write_ops((unsigned char*)"logo", (unsigned char*)(logoparamdata.image),
        LOGOPARAM_OFFSET_IN_LOGO, MAX_LOGOPARAM_SIZE) < 0) {
        printf("Error: %s: store write failed\n", __func__);
        return -1;
    }

    return 0;
}

char* get_logoparam_value(const char* key) {
    if (!logoparam_checkKey(key)) {
        return NULL;
    }

    if (logoparam_initflag == false) {
        if(logoparam_init() < 0)
            return NULL;
    }

    return logoparam_getvalue(key);
}

int update_logoparam_value(const char* key, const char* value) {
    //printf("func: %s Entrance\n",__func__);
    if (!logoparam_checkKey(key)) {
        return -1;
    }
        
    if (logoparam_initflag == false) {
        if(logoparam_init() < 0){
            printf("Error: update_logoparam_value logoparam_init failed\n");
            return -1;
        }
    }

    const char *logoparamValue = logoparam_getvalue(key);
    if (!logoparamValue)
        logoparamValue = "";

    if (!strcmp(value, logoparamValue))
        return 0;

    if (logoparam_setattribute(key, value, true) < 0)
        return -1;

    return write_logoparam_struct();
}

int update_logoparam_ValueByarray(const char** name, const char** value, int arraysize) {
    //printf("func: %s Entrance\n",__func__);
    if (logoparam_initflag == false) {
        if(logoparam_init() < 0){
            printf("Error: update_logoparam_ValueByarray logoparam_init failed\n");
            return -1;
        }
    }

    int index;
    bool isNeedUpdate = false;
    for (index = 0; index < arraysize; index++) {
        if(!logoparam_checkKey(name[index]))
            return -1;

        const char *logoparamValue = logoparam_getvalue(name[index]);
        if (!logoparamValue)
            logoparamValue = "";
         if (strcmp(value[index], logoparamValue)){
            isNeedUpdate = true;
            break;
         }
    }

    if(!isNeedUpdate)
        return 0;

    for (index = 0; index < arraysize; index++) {
        if(logoparam_setattribute(name[index], value[index], true)<0)
            return -1;
    }

    return write_logoparam_struct();
}

void erase_logoparam_data(void)
{
    logoparam_eraseflag = true;
    write_logoparam_struct();
    uboot_logoparam_t logoparamdata;
    if(logoparamdata.image){
        free(logoparamdata.image);
        logoparamdata.image = NULL;
        logoparamdata.crc = NULL;
        logoparamdata.data = NULL;
    }

    uboot_logoparam_attribute_t * pAttr = logoparamattrheader.next;
    memset(&logoparamattrheader, 0, sizeof(uboot_logoparam_attribute_t));
    uboot_logoparam_attribute_t * pTmp = NULL;
    while (pAttr) {
        pTmp = pAttr;
        pAttr = pAttr->next;
        free(pTmp);
    }

    logoparam_initflag = false;
    logoparam_eraseflag = false;
}

