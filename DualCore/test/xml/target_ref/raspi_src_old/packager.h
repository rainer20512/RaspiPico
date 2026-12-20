/******************************************************************************
 * Pack the outgoing i2c data in a wrapper datastructure
 * unpack the incoming i2c data from the wrapper data structure
 *****************************************************************************/

#pragma once

#include <stdbool.h>
#include <stdint.h>

/* Recognized data types, both in datapoints, XML and manual edit */
typedef enum {
  GUI_UINT8   = 0,
  GUI_UINT16  = 1,
  GUI_RGB888  = 2,
  GUI_UINT32  = 3,
  GUI_INT8    = 4,
  GUI_INT16   = 5,
  GUI_INT32   = 6,
  GUI_STRING  = 7,
  GUI_STYLE   = 8,
  GUI_RAWIMG  = 9,
  GUI_FONT    = 10,
  GUI_IMAGE   = 11,
  GUI_LABEL   = 12,
  GUI_MAXELEM = 13,
} XML_Datatype_Enum;


/****************************************************************************** 
 * Answer to command "I2C_CMD_QRY_DPINFO"
 *****************************************************************************/ 
typedef struct {
  uint16_t    num_dp_total;             /* total number of datapoints defined */
  uint16_t    num_dp_per_transfer;      /* max number of datapoints in one transfer ( delimited by SLAVE_TXSIZE ) */
  uint16_t    txbuf_size;               /* Size of tx buffer ( just to guarantee correct binary data              */
} I2C_DPinfo_Answer_T;

/****************************************************************************** 
 * Argument to "I2C_CMD_QRY_DP"
 *****************************************************************************/ 
typedef struct {
  uint16_t    num_first_dp;             /* index of first datapoint requested */
  uint16_t    count;                    /* total number of consecutive datapoints requested */
} I2C_DP_Query_T;

/****************************************************************************** 
 * Information about one Datapoint
 *****************************************************************************/ 
typedef struct {
  uint16_t             ordinal_num;              /* ordinal number                    */
  uint16_t             DP_Id;                    /* unique ID of Datapoint            */
  char                 DP_name[ID_MAXNAMELEN];   /* Null-terminated Name of Datapoint */
  uint16_t             DP_datatype;              /* Datatype of Datapoint             */  
} I2C_DP_Transfer_T;

extern I2C_DPinfo_Answer_T DPinfo;

void    SendParserReset     (void);
void 		SendRawData					(uint8_t *rawdata, uint8_t datalen);
int 		ReadFlexSizePacket 	(uint8_t expectedsize); 
uint8_t *GetReadBuffer 			(void); 
bool 		WaitForSlaveIdle		(void );
bool 		SlaveHasData 				(uint8_t *datalen);
bool 		Get_Version_Info		(void );
bool 		Get_DP_Info					(void );
bool 		Get_DPs							(void );