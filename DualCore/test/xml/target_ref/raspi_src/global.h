#include <stdint.h>

#define SENDBUFSIZE						32			/* Buffersize for i2c write transfers */
#define RECVBUFSIZE						128			/* Buffersize for i2c read  transfers */
extern int i2c_handle;								/* filehandle for i2c device file     */	
extern int txtfile;										/* filehandle for txt file to be send */
extern uint8_t i2c_addr;              /* i2c address (7 bit ) to use        */
extern unsigned 
      char sendbuf[SENDBUFSIZE];			/* i2c send buffer                    */
extern unsigned
      char recvbuf[SENDBUFSIZE];			/* i2c recv buffer                    */
#define TERMINATION_CHAR 			0x04		/* a char that defines end of input   */		
#define IDLESCANWAITMS				50      /* waittime between two wait for idle checks */
#define I2C_TIMEOUTMS					500	  	/* timeout in i2c Operations          */
#define I2C_QRY_ANSWER_WAITMS 50     /* waittime between sending a query and requesting the answer */			
#define I2C_WAITIDLETIMEOUTMS 2000    /* Timeout when waiting for idle      */
#define I2C_BUS               1       /* /dev/i2c-1 = i2c_arm, see Changes.txt 005/006 */
#define TXFLAG_PARSER_RESET		0x10  	/* Tell I2C slave to reset its parser */
#define TXFLAG_QRY_STATUS    	0x11  	/* Tell i2C slave to send its status in next i2c slave read */
#define TXFLAG_RAW_DATA      	0x55  	/* Tell i2c slave, that package contains raw data */
#define I2C_CMD_QRY_VERSION     0x20    /* Tell i2c slave to send its XML/parser version binary     */
#define I2C_CMD_QRY_DPINFO      0x21    /* Tell i2c slave to send info about number of datapoints   */
#define I2C_CMD_GET_DP          0x22    /* Tell i2c slave to send info about certain datapoints   */

#define ID_MAXNAMELEN           16

#define XML_PARSER_VER_MAJOR    1
#define XML_PARSER_VER_MINOR    1
#define XML_PARSER_VER_BUILD    2
#define XML_PARSER_VERSION_STR  STR(XML_PARSER_VER_MAJOR) "." STR(XML_PARSER_VER_MINOR) "." STR(XML_PARSER_VER_BUILD)
#define XML_PARSER_VERSION_BIN  ( ( XML_PARSER_VER_MAJOR << 10 ) | ( XML_PARSER_VER_MINOR <<5 ) | XML_PARSER_VER_BUILD )
#define GET_MAJOR_FROM_BIN(b)   ((uint16_t)b >> 10)
#define GET_MINOR_FROM_BIN(b)   ( ((uint16_t)b >> 5) & 0x1f )
#define GET_BUILD_FROM_BIN(b)   ( ((uint16_t)b) & 0x1f )


/* Answer flag bits for "query status"  */
#define I2C_SLAVEFLAG_BUSY    (1<<0)	/* i2c slave is busy                  */
#define I2C_SLAVEFLAG_HASDATA (1<<1)	/* i2c slave has additional raw data  */	