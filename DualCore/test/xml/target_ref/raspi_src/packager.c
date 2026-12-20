/******************************************************************************
 * Pack the outgoing i2c data in a wrapper datastructure
 * unpack the incoming i2c data from the wrapper data structure
 *****************************************************************************/

 #include <string.h>
 #include <stdbool.h>
 #include <stdio.h>
 #include <unistd.h>
 
 #include "global.h"
 #include "i2c_io.h"
 #include "util.h"
 #include "packager.h"
 
 #define 	DEBUG_PKG				0
  
 /* Define two I2C Buffers for transfers to and receives from clients */
 #if SENDBUFSIZE > RECVBUFSIZE	
 		#define I2CBUFSIZE SENDBUFSIZE
 #else
 		#define I2CBUFSIZE RECVBUFSIZE
 #endif
 
typedef struct{
 	 uint8_t wrlen;									/* total size of packet, length and flags byte excluded! */
 	 uint8_t wrflags;         			/* flag bytes */
 	 uint8_t wrbytes[SENDBUFSIZE];	/* raw transfer data */
} I2C_Write_WrapperT;
 
typedef struct{
 	 uint8_t rdlen;									/* total size of packet, length and flags byte excluded! */
 	 uint8_t rdflags;								/* flag bytes */
 	 uint8_t rdbytes[RECVBUFSIZE];	/* raw transfer data */
} I2C_Read_WrapperT;
 
#define WRAPPER_EXCESS_BYTES		2 /* number of bytes added by length and flag Bytes */

static I2C_Write_WrapperT i2c_wr;
static I2C_Read_WrapperT  i2c_rd;

I2C_DPinfo_Answer_T DPinfo;


/******************************************************************************
 * Read a packet of fixed size into i2c_rd
 * use std timeout as read timeout
 * fixedsize is without length and flag bytes
 * true is returned on success, false on timeout or size diffs
 *****************************************************************************/
static bool ReadFixedSizePacket ( uint8_t fixedsize ) 
{
		uint8_t expectedsize = fixedsize+WRAPPER_EXCESS_BYTES;
		int ret = I2C_IO_ReadRaw(i2c_handle, i2c_addr, (uint8_t *)&i2c_rd, expectedsize);

    if ( ret  != expectedsize ) {
    		printf("Err: Read size diff, got %d, expected %d\n", ret, expectedsize);
    }
		
		/* flag read errors */
	  return ( ret == expectedsize );
}

/******************************************************************************
 * Read a packet of flexible size into i2c_rd.rdbytes
 * Number of read bytes may be lower than expected
 *
 * number of read data bytes is returned in case of success,
 * negative value in case of errors
 *****************************************************************************/
int ReadFlexSizePacket ( uint8_t expectedsize ) 
{
		int 		ret;
		
		if ( expectedsize > 0 ) {
				ret = I2C_IO_ReadRaw(i2c_handle, i2c_addr, i2c_rd.rdbytes, expectedsize);
				if ( ret < 0 ) {
						/* flag read errors */
						fprintf(stderr,"FlexSizeRead: Data Read Error\n");
			  		return ret;
				}
				if ( ret != expectedsize ) {
						fprintf(stderr,"FlexSizeRead: Real (%d) and expected (%d) sizes differ\n",
										ret, expectedsize);
			  }
			  return ret;
		} else {
				return 0;
		}
}

/******************************************************************************
 * Retrun a pointer to the begin of the read buffer 
 * negative value in case of errors
 *****************************************************************************/
uint8_t *GetReadBuffer ( void ) 
{
		return i2c_rd.rdbytes;
}

/******************************************************************************
 * Send the TX-Packet in "i2c_wr" 
 * Use "PackWriteWrapper" to prepare
 *****************************************************************************/
static void WritePacket ( void ) 
{
		int size = i2c_wr.wrlen+WRAPPER_EXCESS_BYTES;
		/* W1: one retry for a failed write, see Changes.txt 009 */
		if ( I2C_IO_WriteRaw(i2c_handle, i2c_addr, (uint8_t *)&i2c_wr, size) != size ) {
				fprintf(stderr,"write retry\n");
				usleep(IDLESCANWAITMS*1000);
				I2C_IO_WriteRaw(i2c_handle, i2c_addr, (uint8_t *)&i2c_wr, size);
		}
		#if DEBUG_PKG
			printf("Master wrote %d bytes, type 0x%02x:", i2c_wr.wrlen+WRAPPER_EXCESS_BYTES, i2c_wr.wrflags);
			if ( i2c_wr.wrflags != TXFLAG_RAW_DATA ) {
					for ( int i=0; i < i2c_wr.wrlen; i++ )
						printf(" %02x", i2c_wr.wrbytes[i]);
			}
			printf("\n");
		#endif
}


/******************************************************************************
 * Prepare a TX-Packet
 * will return false, if datalen exceedes maximum sendbuffer size
 *****************************************************************************/
static bool PackWriteWrapper ( uint8_t flags, uint8_t *rawdata, uint8_t datalen )
{
		i2c_wr.wrlen 	 = datalen;
		i2c_wr.wrflags = flags;
		if ( datalen ) {
			if ( datalen > SENDBUFSIZE ) {
				fprintf(stderr,"Write data too long! (+%d Bytes),not sent!\n", datalen - SENDBUFSIZE);
				return false;
			}
			memmove(i2c_wr.wrbytes, rawdata, datalen);
		}
		return true;
}
 
/******************************************************************************
 * Send raw data to slave,
 * be sure, slave is in idle before send, by using "WaitForSlaveIdle" eg
 *****************************************************************************/
void SendRawData(uint8_t *rawdata, uint8_t datalen)
{
		if ( PackWriteWrapper( TXFLAG_RAW_DATA, rawdata, datalen) )
		{
				WritePacket();
		}
}

/******************************************************************************
 * get the flag bytes from i2c slave and check the "busy" flags
 * all other flags may be queried later by "I2C_GetSlaveFlags"
 * Will do an active wait, as long as slave is busy
 * false is returned, whenever slave does not answer withing timeout period
 * or when total wait time execeedes wait timeout
 *****************************************************************************/
bool WaitForSlaveIdle(void )
{
		bool ret;
		uint32_t stop_time;
		#if DEBUG_PKG	
				uint32_t start_time = timestamp_u32();
		#endif
		
		stop_time = timestamp_u32() + I2C_WAITIDLETIMEOUTMS;
		PackWriteWrapper(TXFLAG_QRY_STATUS, NULL, 0 );
		/* Query Status repeatedly as long as busy flag is set */
		/* and status wait timeour not reached */
		do {
				WritePacket();
				ret = ReadFixedSizePacket(0);
				if ( (i2c_rd.rdflags & I2C_SLAVEFLAG_BUSY) == 0 ) break;
				usleep(IDLESCANWAITMS*1000);
		} while ( ret && timestamp_u32() <= stop_time );

		#if DEBUG_PKG	
	    	printf("%dms waiting for slave idle, got %d\n",timestamp_u32() - start_time, i2c_rd.rdflags); 
		#endif
		return (i2c_rd.rdflags & I2C_SLAVEFLAG_BUSY) == 0;		
}	 

/******************************************************************************
 * Send xml parser reset command to slave
 *****************************************************************************/
void SendParserReset(void)
{
		PackWriteWrapper(TXFLAG_PARSER_RESET, NULL, 0 );
		WritePacket();
		/* give some time to execute cmd */
		usleep(IDLESCANWAITMS*1000);
		/* R2: reset sets BUSY until it is executed, see Changes.txt 007 */
		if ( !WaitForSlaveIdle() ) {
				fprintf(stderr,"Err in SendParserReset: slave not idle\n");
		}
}
/******************************************************************************
 * returns true, if slave has data to be queried by master
 * length of data will be returned in "datalen"
 * call of this routine is vaild only, if "WaitForSlaveIdle" has
 * returned true
 *****************************************************************************/
bool SlaveHasData ( uint8_t *datalen )
{
		bool ret = (i2c_rd.rdflags & I2C_SLAVEFLAG_HASDATA) != 0;
		if ( ret ) {	
				/* length of raw data is stored in length byte */
				*datalen = i2c_rd.rdlen;
				#if DEBUG_PKG	
						printf("Slave has data, len %d\n", *datalen);
				#endif
		} else {
				#if DEBUG_PKG	
						printf("Slave has no data\n");
				#endif
		}
		return ret;		
}

/******************************************************************************
 * get the flag bytes from i2c slave and check the "busy" flags
 * all other flags may be queried later by "I2C_GetSlaveFlags"
 * Will do an active wait, as long as slave is busy
 * false is returned, whenever slave does not answer withing timeout period
 * or when total wait time execeedes wait timeout
 *****************************************************************************/
bool Get_Version_Info(void )
{
		bool ret;
		uint8_t datalen;
		uint32_t stop_time;
		#if DEBUG_PKG	
				uint32_t start_time = timestamp_u32();
		#endif
		
	  
		stop_time = timestamp_u32() + I2C_WAITIDLETIMEOUTMS;
		/* Query Data point info */
		PackWriteWrapper(I2C_CMD_QRY_VERSION, NULL, 0 );
		WritePacket();
		

		/* Read header */
		ret = ReadFixedSizePacket(0);
		if ( !ret ) return false;
    if ( ! SlaveHasData(&datalen ) ) {
	  		fprintf(stderr,"Err in Get_Version_info: No slave data\n");
	  		return false;
    }	
		printf("Expecting pckt of len %d \n", datalen);
			
		int size = ReadFlexSizePacket(datalen);
		if ( ! size ) {
				fprintf(stderr,"Err in Get_Version_info: zero size\n");
				return false;
		}			
 
		uint16_t vbin =  *(uint16_t*)GetReadBuffer();
		uint8_t maj = GET_MAJOR_FROM_BIN(vbin);
		uint8_t min = GET_MINOR_FROM_BIN(vbin);
		uint8_t bld = GET_BUILD_FROM_BIN(vbin);
		printf("Slave Version: %d.%d.%d\n", maj, min, bld);
		if ( maj != XML_PARSER_VER_MAJOR || min != XML_PARSER_VER_MINOR ) {
				printf("Slave Version outdated, expecting %d.%d.X\n",XML_PARSER_VER_MAJOR, XML_PARSER_VER_MINOR );
				return false;
		}
		
		return true;
}	 



/******************************************************************************
 * get the flag bytes from i2c slave and check the "busy" flags
 * all other flags may be queried later by "I2C_GetSlaveFlags"
 * Will do an active wait, as long as slave is busy
 * false is returned, whenever slave does not answer withing timeout period
 * or when total wait time execeedes wait timeout
 *****************************************************************************/
bool Get_DP_Info(void )
{
		bool ret;
		uint8_t datalen;
		uint32_t stop_time;
		#if DEBUG_PKG	
				uint32_t start_time = timestamp_u32();
		#endif
		

	  /* R1: wait for slave idle before query, see Changes.txt 007 */
	  if ( !WaitForSlaveIdle() ) {
	  		fprintf(stderr,"Err in Get_DP_info: slave not idle\n");
	  		return false;
	  }

		stop_time = timestamp_u32() + I2C_WAITIDLETIMEOUTMS;
		/* Query Data point info */
		PackWriteWrapper(I2C_CMD_QRY_DPINFO, NULL, 0 );
		WritePacket();
		
		/* Wait some time to allow slave to setup answer */
		// usleep(I2C_QRY_ANSWER_WAITMS*1000);

		/* Read header */
		ret = ReadFixedSizePacket(0);
		if ( !ret ) return false;
    if ( ! SlaveHasData(&datalen ) ) {
	  		fprintf(stderr,"Err in Get_DP_info: No slave data\n");
	  		return false;
    }	
		printf("Expecting pckt of len %d \n", datalen);
			
		int size = ReadFlexSizePacket(datalen);
		if ( ! size ) {
				fprintf(stderr,"Err in Get_DP_info: zero size\n");
				return false;
		}			
  	if ( size != sizeof(I2C_DPinfo_Answer_T) ) {
				fprintf(stderr,"Err in Get_DP_info: Answer size mismatch\n");
				return false;
		}

		// I2C_DPinfo_Answer_T *buf = *(I2C_DPinfo_Answer_T *)GetReadBuffer();
		DPinfo = *(I2C_DPinfo_Answer_T *)GetReadBuffer();
		
		/* check for correct size of transfer buffer */
		if ( DPinfo.txbuf_size != sizeof(I2C_DP_Transfer_T) ) {
				fprintf(stderr,"Err in Get_DP_info: Transfer buffer size mismatch\n");
				return false;
		}
		printf("%d data points, %d per transfer\n", DPinfo.num_dp_total, DPinfo.num_dp_per_transfer);
		return true;
}	 

/******************************************************************************
 * get the flag bytes from i2c slave and check the "busy" flags
 * all other flags may be queried later by "I2C_GetSlaveFlags"
 * Will do an active wait, as long as slave is busy
 * false is returned, whenever slave does not answer withing timeout period
 * or when total wait time execeedes wait timeout
 *****************************************************************************/
bool Get_DPs(void )
{
		I2C_DP_Query_T qry;
		bool ret;
		uint8_t datalen;
		uint32_t stop_time;
		#if DEBUG_PKG	
				uint32_t start_time = timestamp_u32();
		#endif
		

	  
		/* R1: wait for slave idle instead of fixed wait, see Changes.txt 007 */
		if ( !WaitForSlaveIdle() ) {
				fprintf(stderr,"Err in Get_DPs: slave not idle\n");
				return false;
		}
		stop_time = timestamp_u32() + I2C_WAITIDLETIMEOUTMS;
		for (  uint32_t i=0; i < DPinfo.num_dp_total; ) {
			/* R3: check the answer, one retry, see Changes.txt 008 */
			bool answer_ok = false;
			for ( int attempt = 0; attempt < 2 && !answer_ok; attempt++ ) {
	  		qry.num_first_dp = i;
	  		qry.count = DPinfo.num_dp_per_transfer;
				PackWriteWrapper(I2C_CMD_GET_DP, (uint8_t *)&qry, sizeof(I2C_DP_Query_T));
				WritePacket();

				/* Read header */
				ret = ReadFixedSizePacket(0);
				if ( !ret ) return false;
		    if ( ! SlaveHasData(&datalen ) ) {
			  		fprintf(stderr,"Err in Get_DPs: No slave data\n");
			  		return false;
		    }
				printf("Expecting pckt of len %d \n", datalen);

				int size = ReadFlexSizePacket(datalen);
				if ( ! size ) {
						fprintf(stderr,"Err in Get_DPs: zero size\n");
						return false;
				}
				int num = size / sizeof(I2C_DP_Transfer_T);
				if ( num * sizeof(I2C_DP_Transfer_T) != size ) {
						fprintf(stderr,"Err in Get_DPs: bad total size(%d) with blocksize %d\n", size, (int)sizeof(I2C_DP_Transfer_T) );
						return false;
				}
				I2C_DP_Transfer_T *buf = (I2C_DP_Transfer_T *)GetReadBuffer();
				answer_ok = num > 0;
				for ( int j = 0; j < num; j++ ) {
					if ( buf[j].ordinal_num != i + j ) answer_ok = false;
				}
				if ( !answer_ok ) {
						fprintf(stderr,"Get_DPs: bad answer for dp %u, retry\n", i);
						WaitForSlaveIdle();
						continue;
				}
				printf("%d Data points received\n", num );
				for ( int j = 0; j < num; j++ ) {
					printf("Datapoint %d: ID=%d, N=%.16s,T=%d\n", buf->ordinal_num, buf->DP_Id, buf->DP_name, buf->DP_datatype);
					buf++;
			  }
			}
			if ( !answer_ok ) {
					fprintf(stderr,"Err in Get_DPs: bad answer for dp %u, giving up\n", i);
					return false;
			}

				i += DPinfo.num_dp_per_transfer;
		}

		return true;
}	 
