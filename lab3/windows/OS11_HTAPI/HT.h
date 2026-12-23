//хочу полностью разобраться в этом дерьме


#pragma once //что значат эти директивы
#ifndef NOMINMAX //для чего мне тут макрос
#define NOMINMAX
#endif

#include <Windows.h> //для чего мне тут
#include <cstdint> // это для чего

#ifdef OS11_HTAPI_EXPORTS //такие же вопросы что это
#define HT_API __declspec(dllexport)
#else
#define HT_API __declspec(dllimport)
#endif

namespace HT
{
	struct HT_API HTHANDLE // это типо алиаса на __declspec(dllimport)??? чтобы имена не искажались небыло name mangling??
	{
		HTHANDLE(); //это конструктор
		HTHANDLE(int Capacity, int SecSnapshotInterval, int MaxKeyLength, int MaxPayloadLength, const char FileName[512]); //тоже конструктор
		int Capacity; // размер моего хранилище а конаретно количество бит хранимых???
		int SecSnapshotInterval; // число которое показывает интервал при котором потом будет делать асинхронные сохранения
		int MaxKeyLength; // максимальная длинна ключа вопрос почему максимальная почему не просто длинна ключа??
		int MaxPayloadLength; // такой же вопрос зачем акцент на максималтьной длинне просто длинна ключа?
		char FileName[512]; // просто заголовок имя файла которое храним
		HANDLE File; // дескриптор на файл а что такое дескритор нужен пример желательно схема
		HANDLE FileMapping; // дескриптор на проецирование тобишь на виртуальную память вопрос что это и где храниться
		LPVOID Addr; // а вот самый сок самое хранилище точнее его тело
		char LastErrorMessage[512]; // текстовое оформление ошибки сообщения
		HANDLE Mutex; // дескритор на мьютекс типо ссылка на обхект ядра операционной системы
		HANDLE Ready; // флаг очень странно выглядит
		HANDLE SnapThread; // дескриптор на что на асинхронный поток где происходит сохраниение??
		HANDLE StopEvent; // ну тут понятно
		wchar_t ReadyName[128]; // вот это странно зачем хранить именно широкий символ имя готовности????
		~HTHANDLE(); // ну тут понятно деструктор что происходит про уничтожении объекта
		HTHANDLE(const HTHANDLE&) = delete; // вот это не понятно зачем это
		HTHANDLE& operator=(const HTHANDLE&) = delete;// тоже не понятно зачем
	};

	struct HT_API Element
	{
		Element(); // вообще зачем конструктор для структуры?? почему мы пишем не на классах??
		Element(const void* key, int keylength); // еще конструктор
		Element(const void* key, int keylength, const void* payload, int  payloadlength); // еще конструктор
		Element(Element* oldelement, const void* newpayload, int  newpayloadlength); // консрутор типа other??
		const void* key; // ну типо указатель на сам ключ именно байты только зачем константа??
		int keylength; // длина ключа
		const void* payload; // указатель на значение которое мы храним  только зачем тут указатель
		int payloadlength; // длина тела этого
	};

	HT_API HTHANDLE* Create(int capacity, int interval, int maxKey, int maxPayload, const char* fileName); // вот методы пошли может Create это создать стор ну типо создать хранилише
	HT_API HTHANDLE* Start(const char* fileName); // старт запустить его или чет сделать
	HT_API HTHANDLE* Open(const char* fileName); // open ожет как то открыть
	HT_API BOOL Close(HTHANDLE* storage); // зачем мне тут BOOL почему передаем указатель на диескритор??
	HT_API BOOL Snap(HTHANDLE* storage); // функция которая запускает асинхронный снеп шот
	HT_API BOOL IsRunning(HTHANDLE* storage); // проверка что наше хранилище запушено?? нельзя свести к чтению фалага или события Event

	HT_API BOOL Insert(HTHANDLE* storage, const Element* element); // ну тут по базе создать удалить получить обновить
	HT_API BOOL Delete(HTHANDLE* storage, const Element* key);
	HT_API Element* Get(HTHANDLE* storage, const Element* key);
	HT_API BOOL Update(HTHANDLE* storage, const Element* key, const void* payload, int length);
	HT_API BOOL Increment32(HTHANDLE* storage, const Element* key,
		std::uint32_t* previous, std::uint32_t* current); // не понимаю что значит увеличить именно 32 почему не больше причем тут 32 если у меня ключ или значение не число то что произойдет???
	HT_API void FreeElement(Element* element); // наверное очищение или высвобождение элемента

	HT_API char* GetLastError(HTHANDLE* storage); // вот это получить последнюю ошибку почему нельзя свести
	HT_API void print(const Element* element);

	//честно говоря я бы все переписал на классы было бы. у меня два класса и с ними я бы работал а не с функциями хотя погоди лаба сводиться к использованию dll поэтому тут никак нельзя отказаться от использования функций
}
